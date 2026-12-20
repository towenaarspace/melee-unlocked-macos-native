// The Mac build's MP4 encoder for Export video (port/app/video_export.h): the player's own FFmpeg program
// (Homebrew's, /opt/homebrew/bin or /usr/local/bin), never linked in. The pictures go to it through a pipe and become
// H.264 on the Mac's own encoder (VideoToolbox); the sound is kept beside them and joined as AAC at the end. Without
// FFmpeg, Export video says where to get it.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_export.h"

#include <csignal>
#include <cstdlib>
#include <cstdio>
#include <fcntl.h>
#include <fstream>
#include <spawn.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

extern char** environ;

namespace video_export {
namespace {
namespace fs = std::filesystem;

std::string find_ffmpeg() {
  // MELEE_FFMPEG: another FFmpeg the player (or a test) names.
  if (const char* own = std::getenv("MELEE_FFMPEG"); own && *own && access(own, X_OK) == 0) return own;
  for (const char* path : {"/opt/homebrew/bin/ffmpeg", "/usr/local/bin/ffmpeg"})
    if (access(path, X_OK) == 0) return path;
  return {};
}

// Starts FFmpeg with `args`; its output goes to `log`. stdin_fd: the pipe it reads, or -1 for none.
pid_t start(const std::vector<std::string>& args, int stdin_fd, const fs::path& log) {
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  if (stdin_fd >= 0) posix_spawn_file_actions_adddup2(&fa, stdin_fd, 0);
  else posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
  posix_spawn_file_actions_addopen(&fa, 2, log.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0600);
  std::vector<char*> argv;
  for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
  argv.push_back(nullptr);
  pid_t pid = 0;
  const int rc = posix_spawn(&pid, args[0].c_str(), &fa, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&fa);
  return rc == 0 ? pid : -1;
}
bool finished_ok(pid_t pid) {
  int status = 0;
  return waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}
// FFmpeg's last words, for the reason shown when it stops.
std::string last_line(const fs::path& log) {
  std::ifstream f(log);
  std::string line, last;
  while (std::getline(f, line)) if (!line.empty()) last = line;
  return last.empty() ? "FFmpeg stopped" : "FFmpeg: " + last;
}

class MacEncoder : public Encoder {
 public:
  explicit MacEncoder(std::string ffmpeg) : ffmpeg_(std::move(ffmpeg)) {}
  ~MacEncoder() override {
    if (pipe_ >= 0) close(pipe_);
    if (pid_ > 0) { kill(pid_, SIGTERM); waitpid(pid_, nullptr, 0); }
    std::error_code ec;
    if (!work_.empty()) fs::remove_all(work_, ec);
  }
  bool open(const fs::path& out, int width, int height, int fps, uint32_t rate, int channels, std::string* error) override {
    out_ = out; width_ = width; height_ = height; rate_ = rate; channels_ = channels;
    std::error_code ec;
    work_ = out.parent_path() / (".melee-export-" + std::to_string(getpid()));
    fs::create_directories(work_, ec);
    if (ec) { *error = "could not make a work folder beside the video: " + ec.message(); work_.clear(); return false; }
    log_ = work_ / "ffmpeg.log";
    int fds[2];
    if (pipe(fds) != 0) { *error = "could not start FFmpeg"; return false; }
    fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    signal(SIGPIPE, SIG_IGN);   // a stopped FFmpeg is a failed write here, not the end of this program
    const std::string size = std::to_string(width) + "x" + std::to_string(height);
    const std::string bits = std::to_string(int64_t(width) * height * fps / 6);   // as the Linux encoder: about 20 Mb/s at 1080p60
    pid_ = start({ffmpeg_, "-hide_banner", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", size,
                  "-r", std::to_string(fps), "-i", "pipe:0", "-c:v", "h264_videotoolbox", "-b:v", bits, "-pix_fmt", "yuv420p",
                  (work_ / "video.mp4").string()},
                 fds[0], log_);
    close(fds[0]);
    pipe_ = fds[1];
    if (pid_ <= 0) { *error = "could not start FFmpeg"; return false; }
    if (channels > 0 && rate > 0) {
      sound_.open(work_ / "sound.pcm", std::ios::binary);
      if (!sound_) { *error = "could not write the sound beside the video"; return false; }
    }
    frame_.assign(size_t(width) * height * 3, 0);
    return true;
  }
  bool video(const uint8_t* rgb, int64_t frame, std::string* error) override {
    // A frame the dump skipped repeats the one before it, so the pictures keep the sound's time.
    while (next_ < frame) { if (!write_frame(frame_.data(), error)) return false; ++next_; }
    std::copy(rgb, rgb + frame_.size(), frame_.begin());
    if (!write_frame(frame_.data(), error)) return false;
    ++next_;
    return true;
  }
  bool audio(const int16_t* samples, size_t frames, int64_t, std::string* error) override {
    if (!sound_.is_open()) return true;
    sound_.write(reinterpret_cast<const char*>(samples), std::streamsize(frames * channels_ * sizeof(int16_t)));
    if (!sound_) { *error = "could not write the sound beside the video"; return false; }
    return true;
  }
  bool finish(std::string* error) override {
    close(pipe_); pipe_ = -1;
    const pid_t pid = pid_; pid_ = -1;
    if (!finished_ok(pid)) { *error = last_line(log_); return false; }
    std::error_code ec;
    if (!sound_.is_open()) {
      fs::rename(work_ / "video.mp4", out_, ec);
      if (ec) { *error = "could not put the video in place: " + ec.message(); return false; }
      return true;
    }
    sound_.close();
    const pid_t join = start({ffmpeg_, "-hide_banner", "-loglevel", "error", "-y", "-i", (work_ / "video.mp4").string(),
                              "-f", "s16le", "-ar", std::to_string(rate_), "-ac", std::to_string(channels_), "-i", (work_ / "sound.pcm").string(),
                              "-c:v", "copy", "-c:a", "aac", "-b:a", "192k", "-movflags", "+faststart", out_.string()},
                             -1, log_);
    if (join <= 0) { *error = "could not start FFmpeg"; return false; }
    if (!finished_ok(join)) { *error = last_line(log_); return false; }
    return true;
  }

 private:
  bool write_frame(const uint8_t* data, std::string* error) {
    size_t left = frame_.size();
    while (left) {
      const ssize_t n = write(pipe_, data, left);
      if (n <= 0) { *error = last_line(log_); return false; }
      data += n; left -= size_t(n);
    }
    return true;
  }
  std::string ffmpeg_;
  fs::path out_, work_, log_;
  int width_ = 0, height_ = 0, channels_ = 0;
  uint32_t rate_ = 0;
  int pipe_ = -1;
  pid_t pid_ = -1;
  int64_t next_ = 0;
  std::vector<uint8_t> frame_;
  std::ofstream sound_;
};
}  // namespace

std::unique_ptr<Encoder> make_encoder(std::string* error) {
  std::string ffmpeg = find_ffmpeg();
  if (ffmpeg.empty()) {
    if (error) *error = "Export video uses FFmpeg, which is not installed. Install it with Homebrew (brew install ffmpeg), then try again.";
    return nullptr;
  }
  return std::make_unique<MacEncoder>(std::move(ffmpeg));
}
}  // namespace video_export
