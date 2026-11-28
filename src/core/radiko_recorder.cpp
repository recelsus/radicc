#include "core/radiko_recorder.h"

#include "core/cancellation.h"
#include "utils/error.h"
#include "utils/log.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/bsf.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
}

#include <atomic>
#include <cerrno>
#include <climits>
#include <cstring>
#include <filesystem>
#include <memory>
#include <random>
#include <system_error>

#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>

namespace radicc {
namespace {

struct InputDeleter {
  void operator()(AVFormatContext* context) const { avformat_close_input(&context); }
};
struct OutputDeleter {
  void operator()(AVFormatContext* context) const {
    if (context->pb && !(context->oformat->flags & AVFMT_NOFILE)) avio_closep(&context->pb);
    avformat_free_context(context);
  }
};
struct PacketDeleter {
  void operator()(AVPacket* packet) const { av_packet_free(&packet); }
};
struct BsfDeleter {
  void operator()(AVBSFContext* bsf) const { av_bsf_free(&bsf); }
};
using InputPtr = std::unique_ptr<AVFormatContext, InputDeleter>;
using OutputPtr = std::unique_ptr<AVFormatContext, OutputDeleter>;
using PacketPtr = std::unique_ptr<AVPacket, PacketDeleter>;
using BsfPtr = std::unique_ptr<AVBSFContext, BsfDeleter>;

// Temporary recordings that are still open, so that a signal handler can remove them.
// Each slot is FREE, WRITING (path being stored) or READY; only READY paths are read
// from the handler, which keeps remove_pending_recordings() async-signal-safe.
constexpr int kSlotFree = 0;
constexpr int kSlotWriting = 1;
constexpr int kSlotReady = 2;
constexpr std::size_t kPendingSlotCount = 16;
struct PendingSlot {
  std::atomic<int> state{kSlotFree};
  char path[PATH_MAX] = {};
};
PendingSlot g_pending_slots[kPendingSlotCount];

// Returns null when the path is too long or every slot is in use.
PendingSlot* register_pending(const std::string& path) {
  if (path.size() >= PATH_MAX) return nullptr;
  for (auto& slot : g_pending_slots) {
    int expected = kSlotFree;
    if (!slot.state.compare_exchange_strong(expected, kSlotWriting)) continue;
    std::memcpy(slot.path, path.c_str(), path.size() + 1);
    slot.state.store(kSlotReady);
    return &slot;
  }
  return nullptr;
}

void unregister_pending(PendingSlot*& slot) {
  if (slot) slot->state.store(kSlotFree);
  slot = nullptr;
}

std::string random_suffix() {
  static constexpr char kChars[] = "abcdefghijklmnopqrstuvwxyz0123456789";
  std::random_device device;
  std::uniform_int_distribution<int> dist(0, static_cast<int>(sizeof(kChars) - 2));
  std::string suffix;
  for (int i = 0; i < 12; ++i) suffix.push_back(kChars[dist(device)]);
  return suffix;
}

// Defer termination signals in this thread while a temporary file and its cleanup slot
// change together. pthread_sigmask is used because the library may run on worker threads.
class ScopedTerminationSignalBlock {
 public:
  ScopedTerminationSignalBlock() {
    sigset_t signals;
    if (sigemptyset(&signals) != 0
        || sigaddset(&signals, SIGINT) != 0
        || sigaddset(&signals, SIGTERM) != 0
        || sigaddset(&signals, SIGHUP) != 0) return;
    active_ = pthread_sigmask(SIG_BLOCK, &signals, &previous_mask_) == 0;
  }

  ~ScopedTerminationSignalBlock() {
    if (active_) pthread_sigmask(SIG_SETMASK, &previous_mask_, nullptr);
  }

  ScopedTerminationSignalBlock(const ScopedTerminationSignalBlock&) = delete;
  ScopedTerminationSignalBlock& operator=(const ScopedTerminationSignalBlock&) = delete;

  bool active() const { return active_; }

 private:
  sigset_t previous_mask_{};
  bool active_ = false;
};

// A uniquely named file beside the destination. It is created with mode 0666 so the
// process umask applies (mkstemp would force 0600), and removed unless committed.
// When it cannot be created, error() explains why and valid() is false.
class TemporaryOutput {
 public:
  explicit TemporaryOutput(const std::string& target_path) {
    const auto parent = std::filesystem::path(target_path).parent_path();
    const auto directory = parent.empty() ? std::filesystem::path(".") : parent;
    for (int attempt = 0; attempt < 16; ++attempt) {
      const std::string candidate = (directory / (".radicc-" + random_suffix() + ".m4a.part")).string();
      if (candidate.size() >= PATH_MAX) {
        error_ = "temporary recording path is too long: " + candidate;
        return;
      }
      path_ = candidate;
      ScopedTerminationSignalBlock signal_block;
      if (!signal_block.active()) {
        path_.clear();
        error_ = "failed to block termination signals";
        return;
      }
      const int fd = open(path_.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
      if (fd < 0) {
        const int open_error = errno;
        path_.clear();
        if (open_error == EEXIST) continue;
        error_ = "cannot create " + candidate + ": " + std::strerror(open_error);
        return;
      }
      close(fd);
      slot_ = register_pending(candidate);
      if (!slot_) {
        unlink(candidate.c_str());
        path_.clear();
        error_ = "too many recordings in progress (limit " + std::to_string(kPendingSlotCount) + ")";
        return;
      }
      return;
    }
    error_ = "could not choose a unique temporary file name in " + directory.string();
  }

  ~TemporaryOutput() {
    ScopedTerminationSignalBlock signal_block;
    if (!path_.empty()) {
      std::error_code error;
      std::filesystem::remove(path_, error);
    }
    unregister_pending(slot_);
  }

  TemporaryOutput(const TemporaryOutput&) = delete;
  TemporaryOutput& operator=(const TemporaryOutput&) = delete;

  bool valid() const { return !path_.empty(); }
  const std::string& path() const { return path_; }
  const std::string& error() const { return error_; }

  // Moves the finished recording into place. Blocking signals is best effort: if a
  // handler runs after the rename it only fails to unlink the old temporary path.
  void commit(const std::string& target_path) {
    ScopedTerminationSignalBlock signal_block;
    std::error_code error;
    std::filesystem::rename(path_, target_path, error);
    if (error) fail("Failed to move the recording to " + target_path + ": " + error.message());
    unregister_pending(slot_);
    path_.clear();
  }

 private:
  std::string path_;
  std::string error_;
  PendingSlot* slot_ = nullptr;
};

// Audio beyond a chunk's requested length that is tolerated before the stream is
// treated as live (segments are about 5 s; the last chunk is rounded up to 5 s).
constexpr int64_t kChunkOverrunSeconds = 30;

// Last libav failure on this thread, reported when every source fails.
thread_local std::string g_last_libav_error;
enum class SourceFailureKind { other, stream_access };
thread_local SourceFailureKind g_last_source_failure_kind = SourceFailureKind::other;

std::string av_error_to_string(int errnum) {
  char buf[AV_ERROR_MAX_STRING_SIZE] = {0};
  return av_make_error_string(buf, sizeof(buf), errnum);
}

bool log_failure(const std::string& message, SourceFailureKind kind = SourceFailureKind::other) {
  log_error("libav: " + message);
  g_last_libav_error = message;
  g_last_source_failure_kind = kind;
  return false;
}

bool log_failure(const std::string& message, int errnum, SourceFailureKind kind = SourceFailureKind::other) {
  return log_failure(message + ": " + av_error_to_string(errnum), kind);
}

int find_stream_index(const AVFormatContext* input, AVMediaType type) {
  for (unsigned i = 0; i < input->nb_streams; ++i) {
    if (input->streams[i]->codecpar->codec_type == type) return static_cast<int>(i);
  }
  return -1;
}

// Polled by libav during blocking I/O; a non-zero result aborts it with AVERROR_EXIT.
int interrupt_requested(void*) {
  return cancellation_requested() ? 1 : 0;
}
const AVIOInterruptCB kInterruptCallback{interrupt_requested, nullptr};

// avformat_open_input frees the context and leaves it null on failure.
int open_input(InputPtr& input, const std::string& url, AVDictionary** options) {
  AVFormatContext* raw = avformat_alloc_context();
  if (!raw) return AVERROR(ENOMEM);
  raw->interrupt_callback = kInterruptCallback;
  const int rc = avformat_open_input(&raw, url.c_str(), nullptr, options);
  input.reset(raw);
  return rc;
}

// Writes the audio of successive chunks into one m4a with continuous timestamps.
class AudioRemuxer {
 public:
  AudioRemuxer(std::string output_path, const RecordingMetadata& metadata)
      : output_path_(std::move(output_path)), metadata_(metadata) {}

  // `expected_seconds` is the chunk's requested length. Reading stops with a stream
  // access failure if far more audio arrives: Radiko is then serving a live stream,
  // which would otherwise be recorded instead of the broadcast, or never end.
  bool write_chunk(AVFormatContext* input, int audio_index, std::size_t chunk_index, int expected_seconds) {
    const AVStream* in_audio = input->streams[audio_index];
    if (!output_ && !open(in_audio)) return false;
    const int64_t chunk_start_ts = next_audio_ts_;
    const int64_t chunk_limit_ts = chunk_start_ts + av_rescale_q(
        static_cast<int64_t>(expected_seconds) + kChunkOverrunSeconds, AVRational{1, 1}, out_audio_->time_base);
    const auto overran = [&] {
      return next_audio_ts_ > chunk_limit_ts
          ? log_failure("chunk " + std::to_string(chunk_index) + " returned more than "
              + std::to_string(expected_seconds) + "s of audio; Radiko may be serving a live stream "
              "instead of the broadcast", SourceFailureKind::stream_access)
          : true;
    };

    PacketPtr packet(av_packet_alloc());
    PacketPtr filtered(bsf_ ? av_packet_alloc() : nullptr);
    if (!packet || (bsf_ && !filtered)) {
      return log_failure("packet allocation failed on chunk " + std::to_string(chunk_index));
    }

    int rc = 0;
    while ((rc = av_read_frame(input, packet.get())) >= 0) {
      if (packet->stream_index != audio_index) {
        av_packet_unref(packet.get());
        continue;
      }
      if (!bsf_) {
        const int write_rc = write_packet(packet.get(), in_audio);
        av_packet_unref(packet.get());
        if (write_rc < 0) return log_failure("packet write failed on chunk " + std::to_string(chunk_index));
        if (!overran()) return false;
        continue;
      }
      if (av_bsf_send_packet(bsf_.get(), packet.get()) == 0) {
        while (av_bsf_receive_packet(bsf_.get(), filtered.get()) == 0) {
          const int write_rc = write_packet(filtered.get(), in_audio);
          av_packet_unref(filtered.get());
          if (write_rc < 0) {
            return log_failure("filtered packet write failed on chunk " + std::to_string(chunk_index));
          }
        }
      }
      av_packet_unref(packet.get());
      if (!overran()) return false;
    }
    if (rc != AVERROR_EOF) {
      return log_failure("av_read_frame failed on chunk " + std::to_string(chunk_index), rc,
          SourceFailureKind::stream_access);
    }
    return true;
  }

  bool finish() {
    if (!output_ || !wrote_packets_) return log_failure("source produced no writable audio packets");
    const int rc = av_write_trailer(output_.get());
    if (rc < 0) return log_failure("av_write_trailer failed", rc);
    return true;
  }

 private:
  bool open(const AVStream* in_audio) {
    bool image_added = false;
    if (open_output(in_audio, true, image_added)) return true;
    if (!image_added) return false;

    log_warning("libav: cover image failed; retrying with audio only");
    output_.reset();
    bsf_.reset();
    out_audio_ = nullptr;
    next_audio_ts_ = 0;
    wrote_packets_ = false;
    bool unused_image_added = false;
    return open_output(in_audio, false, unused_image_added);
  }

  bool open_output(const AVStream* in_audio, bool include_image, bool& image_added) {
    AVFormatContext* raw = nullptr;
    int rc = avformat_alloc_output_context2(&raw, nullptr, "mp4", output_path_.c_str());
    if (rc < 0) return log_failure("avformat_alloc_output_context2 failed", rc);
    output_.reset(raw);
    raw->interrupt_callback = kInterruptCallback;

    out_audio_ = avformat_new_stream(raw, nullptr);
    if (!out_audio_) return log_failure("avformat_new_stream (audio) returned null");
    rc = avcodec_parameters_copy(out_audio_->codecpar, in_audio->codecpar);
    if (rc < 0) return log_failure("avcodec_parameters_copy failed", rc);
    out_audio_->codecpar->codec_tag = 0;
    out_audio_->time_base = in_audio->time_base;

    int image_index = -1;
    int out_image_index = -1;
    InputPtr image;
    if (include_image) {
      image = open_cover_image(image_index, out_image_index);
      image_added = static_cast<bool>(image);
    }
    init_aac_filter(in_audio);

    if (!metadata_.artist.empty()) av_dict_set(&raw->metadata, "artist", metadata_.artist.c_str(), 0);
    if (!metadata_.album.empty()) av_dict_set(&raw->metadata, "album", metadata_.album.c_str(), 0);

    if (!(raw->oformat->flags & AVFMT_NOFILE)) {
      rc = avio_open2(&raw->pb, output_path_.c_str(), AVIO_FLAG_WRITE, &raw->interrupt_callback, nullptr);
      if (rc < 0) return log_failure("avio_open failed for " + output_path_, rc);
    }
    rc = avformat_write_header(raw, nullptr);
    if (rc < 0) return log_failure("avformat_write_header failed", rc);

    if (image && !write_cover_image(image.get(), image_index, out_image_index)) return false;
    return true;
  }

  // Adds an attached_pic stream when the image can be read. Failures are non-fatal.
  InputPtr open_cover_image(int& image_index, int& out_image_index) {
    if (metadata_.image_url.empty()) return {};
    InputPtr image;
    const int rc = open_input(image, metadata_.image_url, nullptr);
    if (rc < 0) {
      log_warning("libav: avformat_open_input(image) failed: " + av_error_to_string(rc) + " (non-fatal)");
      return {};
    }
    if (avformat_find_stream_info(image.get(), nullptr) < 0) return {};
    image_index = find_stream_index(image.get(), AVMEDIA_TYPE_VIDEO);
    if (image_index < 0) return {};

    AVCodecParameters* copied = avcodec_parameters_alloc();
    if (!copied) return {};
    if (avcodec_parameters_copy(copied, image->streams[image_index]->codecpar) < 0) {
      avcodec_parameters_free(&copied);
      return {};
    }
    AVStream* out_image = avformat_new_stream(output_.get(), nullptr);
    if (!out_image) {
      avcodec_parameters_free(&copied);
      return {};
    }
    avcodec_parameters_free(&out_image->codecpar);
    out_image->codecpar = copied;
    out_image->codecpar->codec_tag = 0;
    out_image->disposition |= AV_DISPOSITION_ATTACHED_PIC;
    out_image_index = out_image->index;
    return image;
  }

  bool write_cover_image(AVFormatContext* image, int image_index, int out_image_index) {
    PacketPtr packet(av_packet_alloc());
    if (!packet) return false;
    while (av_read_frame(image, packet.get()) >= 0) {
      const bool is_image = packet->stream_index == image_index;
      if (is_image) {
        packet->stream_index = out_image_index;
        return av_interleaved_write_frame(output_.get(), packet.get()) >= 0;
      }
      av_packet_unref(packet.get());
    }
    return false;
  }

  void init_aac_filter(const AVStream* in_audio) {
    if (in_audio->codecpar->codec_id != AV_CODEC_ID_AAC) return;
    const AVBitStreamFilter* filter = av_bsf_get_by_name("aac_adtstoasc");
    AVBSFContext* raw = nullptr;
    if (!filter || av_bsf_alloc(filter, &raw) != 0) return;
    BsfPtr bsf(raw);
    avcodec_parameters_copy(bsf->par_in, in_audio->codecpar);
    bsf->time_base_in = in_audio->time_base;
    if (av_bsf_init(bsf.get()) == 0) bsf_ = std::move(bsf);
  }

  int write_packet(AVPacket* packet, const AVStream* in_audio) {
    packet->stream_index = out_audio_->index;
    int64_t duration = packet->duration > 0
        ? av_rescale_q(packet->duration, in_audio->time_base, out_audio_->time_base)
        : 0;
    if (duration <= 0 && in_audio->codecpar->frame_size > 0 && in_audio->codecpar->sample_rate > 0) {
      duration = av_rescale_q(
          in_audio->codecpar->frame_size,
          AVRational{1, in_audio->codecpar->sample_rate},
          out_audio_->time_base);
    }
    if (duration <= 0) duration = 1;

    packet->pts = next_audio_ts_;
    packet->dts = next_audio_ts_;
    packet->duration = duration;
    const int rc = av_interleaved_write_frame(output_.get(), packet);
    if (rc == 0) {
      wrote_packets_ = true;
      next_audio_ts_ += duration;
    }
    return rc;
  }

  std::string output_path_;
  const RecordingMetadata& metadata_;
  OutputPtr output_;
  BsfPtr bsf_;
  AVStream* out_audio_ = nullptr;
  int64_t next_audio_ts_ = 0;
  bool wrote_packets_ = false;
};

bool record_source(
    const RadikoStreamPlan& stream_plan,
    const RadikoStreamSource& source,
    const std::string& output_path,
    const RecordingMetadata& metadata) {
  if (source.chunks.empty()) return log_failure("stream source is empty");
  // The last chunk is the one closest to now; if Radiko serves it as requested, the
  // earlier ones are available too. One or two small requests per source. Only Radiko's HTTP
  // playlists are checked (other inputs, such as local files in tests, have no live mode).
  const RadikoStreamChunk& last_chunk = source.chunks.back();
  if (last_chunk.url.rfind("http", 0) == 0) {
    if (const auto problem = check_timefree_chunk(stream_plan, last_chunk)) {
      return log_failure(*problem, SourceFailureKind::stream_access);
    }
  }

  AudioRemuxer remuxer(output_path, metadata);
  for (std::size_t chunk_index = 0; chunk_index < source.chunks.size(); ++chunk_index) {
    const std::string chunk = " on chunk " + std::to_string(chunk_index);
    AVDictionary* options = nullptr;
    av_dict_set(&options, "headers", stream_plan.request_headers.c_str(), 0);
    av_dict_set(&options, "http_seekable", "0", 0);
    av_dict_set(&options, "seekable", "0", 0);
    InputPtr input;
    int rc = open_input(input, source.chunks[chunk_index].url, &options);
    av_dict_free(&options);
    if (rc < 0) return log_failure("avformat_open_input failed" + chunk, rc, SourceFailureKind::stream_access);

    rc = avformat_find_stream_info(input.get(), nullptr);
    if (rc < 0) {
      return log_failure("avformat_find_stream_info failed" + chunk, rc, SourceFailureKind::stream_access);
    }

    const int audio_index = find_stream_index(input.get(), AVMEDIA_TYPE_AUDIO);
    if (audio_index < 0) return log_failure("audio stream not found" + chunk, SourceFailureKind::stream_access);
    if (!remuxer.write_chunk(input.get(), audio_index, chunk_index, source.chunks[chunk_index].duration_seconds)) {
      return false;
    }
  }
  return remuxer.finish();
}

}  // namespace

void remove_pending_recordings() noexcept {
  for (auto& slot : g_pending_slots) {
    if (slot.state.load() == kSlotReady) unlink(slot.path);
  }
}

void record_radiko(
    const RadikoStreamPlan& stream_plan,
    const std::string& output_path,
    const RecordingMetadata& metadata) {
  const std::filesystem::path parent = std::filesystem::path(output_path).parent_path();
  if (!parent.empty()) {
    std::error_code error;
    std::filesystem::create_directories(parent, error);
    if (error) fail("Failed to create directory " + parent.string() + ": " + error.message());
  }

  TemporaryOutput temporary(output_path);
  if (!temporary.valid()) fail("Failed to prepare the recording: " + temporary.error());

  // FFmpeg's log level is process-wide, so it is left to the host (the CLI sets it).
  g_last_libav_error.clear();
  bool only_stream_access_failures = !stream_plan.sources.empty();
  for (std::size_t source_index = 0; source_index < stream_plan.sources.size(); ++source_index) {
    const auto& source = stream_plan.sources[source_index];
    log_info("libav: trying source " + std::to_string(source_index)
        + " with " + std::to_string(source.chunks.size()) + " chunks");
    g_last_source_failure_kind = SourceFailureKind::other;
    if (record_source(stream_plan, source, temporary.path(), metadata)) {
      temporary.commit(output_path);
      return;
    }
    only_stream_access_failures = only_stream_access_failures
        && g_last_source_failure_kind == SourceFailureKind::stream_access;
    throw_if_cancelled();
    log_warning("libav: source " + std::to_string(source_index) + " failed");
  }
  const std::string message = "Failed to record the broadcast: "
      + (g_last_libav_error.empty() ? std::string("no stream source is available") : g_last_libav_error);
  if (only_stream_access_failures) throw StreamAccessError(message);
  fail(message);
}

} // namespace radicc
