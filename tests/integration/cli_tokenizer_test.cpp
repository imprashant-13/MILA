#include <gtest/gtest.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <string>
#include <vector>

namespace {

const std::string kTestDataDir = MILA_TESTDATA_DIR;

struct ProcessResult {
  int status = -1;
  std::string out;
  std::string err;
};

ProcessResult run_cli(std::vector<std::string> args) {
  int out_pipe[2]{-1, -1};
  int err_pipe[2]{-1, -1};

  if (pipe(out_pipe) != 0 || pipe(err_pipe) != 0) {
    ADD_FAILURE() << "pipe failed: " << errno;
    if (out_pipe[0] >= 0) {
      close(out_pipe[0]);
      close(out_pipe[1]);
    }
    if (err_pipe[0] >= 0) {
      close(err_pipe[0]);
      close(err_pipe[1]);
    }
    return {};
  }

  const pid_t pid = fork();
  if (pid < 0) {
    ADD_FAILURE() << "fork failed: " << errno;
    close(out_pipe[0]);
    close(out_pipe[1]);
    close(err_pipe[0]);
    close(err_pipe[1]);
    return {};
  }

  if (pid == 0) {
    dup2(out_pipe[1], STDOUT_FILENO);
    dup2(err_pipe[1], STDERR_FILENO);
    close(out_pipe[0]);
    close(out_pipe[1]);
    close(err_pipe[0]);
    close(err_pipe[1]);

    std::vector<char*> argv;
    argv.push_back(const_cast<char*>(MILA_EXECUTABLE));
    for (auto& arg : args) {
      argv.push_back(arg.data());
    }
    argv.push_back(nullptr);

    execv(MILA_EXECUTABLE, argv.data());
    _exit(127);
  }

  close(out_pipe[1]);
  close(err_pipe[1]);

  ProcessResult result;
  std::array<pollfd, 2> fds{{{out_pipe[0], POLLIN, 0}, {err_pipe[0], POLLIN, 0}}};
  std::array<char, 4096> buffer{};
  int open_fds = 2;

  while (open_fds > 0) {
    const int ready = poll(fds.data(), fds.size(), -1);
    if (ready < 0) {
      if (errno == EINTR) {
        continue;
      }
      ADD_FAILURE() << "poll failed: " << errno;
      break;
    }

    for (std::size_t i = 0; i < fds.size(); ++i) {
      if (fds[i].fd < 0 || !(fds[i].revents & (POLLIN | POLLHUP | POLLERR))) {
        continue;
      }
      const ssize_t n = read(fds[i].fd, buffer.data(), buffer.size());
      if (n > 0) {
        (i == 0 ? result.out : result.err).append(buffer.data(), static_cast<std::size_t>(n));
      } else if (n == 0 || errno != EINTR) {
        close(fds[i].fd);
        fds[i].fd = -1;
        --open_fds;
      }
    }
  }

  for (auto& fd : fds) {
    if (fd.fd >= 0) {
      close(fd.fd);
    }
  }

  int status = 0;
  while (waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR) {
      ADD_FAILURE() << "waitpid failed: " << errno;
      return {-1, result.out, result.err};
    }
  }

  result.status = WIFEXITED(status) ? WEXITSTATUS(status) : 128;
  return result;
}

}  // namespace

TEST(Cli, OneAndTwoFiles) {
  const auto one = run_cli({"tokenize", kTestDataDir + "/valid_a.cpp"});
  EXPECT_EQ(one.status, 0);
  EXPECT_NE(one.out.find("valid_a.cpp:4:1 keyword int"), std::string::npos);

  const auto two = run_cli({
      "tokenize",
      kTestDataDir + "/valid_a.cpp",
      kTestDataDir + "/valid_b.cpp",
  });
  EXPECT_EQ(two.status, 0);
  EXPECT_NE(two.out.find("valid_b.cpp:"), std::string::npos);
}

TEST(Cli, DeterministicAndHeaderIsolated) {
  const auto first = run_cli({"tokenize", kTestDataDir + "/valid_a.cpp"});
  const auto second = run_cli({"tokenize", kTestDataDir + "/valid_a.cpp"});
  EXPECT_EQ(first.out, second.out);

  const auto header_test = run_cli({"tokenize", kTestDataDir + "/include_guard/main.cpp"});
  EXPECT_EQ(header_test.status, 0);
  EXPECT_EQ(header_test.out.find("SENTINEL_FROM_HEADER"), std::string::npos);
}

TEST(Cli, InvalidArgumentsFail) {
  const std::vector<std::vector<std::string>> bad_invocations{
      {},
      {"tokenize"},
      {"analyze", "x"},
      {"tokenize", "--unknown"},
  };
  for (const auto& args : bad_invocations) {
    const auto result = run_cli(args);
    EXPECT_NE(result.status, 0);
    EXPECT_FALSE(result.err.empty());
  }
}

TEST(Cli, InvalidFilesFailWhileValidFilesStillPrint) {
  const std::vector<std::string> bad_paths{
      kTestDataDir + "/missing.cpp",
      kTestDataDir,
      kTestDataDir + "/invalid_utf8.bin.cpp",
  };
  for (const auto& bad : bad_paths) {
    const auto result = run_cli({"tokenize", bad});
    EXPECT_NE(result.status, 0);
    EXPECT_NE(result.err.find(bad), std::string::npos);
  }

  const auto mixed = run_cli({
      "tokenize",
      kTestDataDir + "/valid_a.cpp",
      kTestDataDir + "/missing.cpp",
  });
  EXPECT_NE(mixed.status, 0);
  EXPECT_NE(mixed.out.find("valid_a.cpp:"), std::string::npos);
  EXPECT_NE(mixed.err.find("missing.cpp"), std::string::npos);
}
