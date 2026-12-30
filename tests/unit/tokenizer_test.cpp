#include "mila/tokenizer.hpp"

#include <fcntl.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>

namespace {

const std::filesystem::path kTestDataDir = MILA_TESTDATA_DIR;

struct TempFile {
  std::filesystem::path path;

  explicit TempFile(std::string_view contents) {
    std::string tmpl = (std::filesystem::temp_directory_path() / "mila_XXXXXX.cpp").string();
    const int fd = mkstemps(tmpl.data(), 4);
    if (fd < 0) {
      ADD_FAILURE() << "mkstemps failed: " << errno;
    } else {
      std::size_t written = 0;
      while (written < contents.size()) {
        const ssize_t n = write(fd, contents.data() + written, contents.size() - written);
        if (n < 0 && errno == EINTR) {
          continue;
        }
        if (n <= 0) {
          ADD_FAILURE() << "write failed: " << errno;
          break;
        }
        written += static_cast<std::size_t>(n);
      }
      close(fd);
    }
    path = tmpl;
  }

  ~TempFile() {
    if (!path.empty()) {
      std::error_code ec;
      std::filesystem::remove(path, ec);
    }
  }
};

mila::TokenizeResult tokenize_text(std::string_view text) {
  TempFile file{text};
  return mila::tokenize_file(file.path);
}

bool contains_token(const mila::TokenizeResult& result, std::string_view spelling) {
  for (const auto& token : result.tokens) {
    if (token.spelling == spelling) {
      return true;
    }
  }
  return false;
}

}  // namespace

TEST(Tokenizer, CommentsAreExcludedAndTouchingTokensRemainDistinct) {
  const auto result = tokenize_text("int/*x*/a; // eof comment");
  ASSERT_TRUE(result.ok);
  ASSERT_EQ(result.tokens.size(), 3u);
  EXPECT_EQ(result.tokens[0].spelling, "int");
  EXPECT_EQ(result.tokens[1].spelling, "a");
}

TEST(Tokenizer, CommentMarkersInsideStringsAreLiteral) {
  const auto result = tokenize_text("const char* s = \"// /*\";");
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(contains_token(result, "\"// /*\""));
}

TEST(Tokenizer, StringFormsAndAdjacentStrings) {
  const auto result = tokenize_text("u8\"a\" u\"b\" U\"c\" L\"d\" \"x\"\"y\"");
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(contains_token(result, "u8\"a\""));
  EXPECT_TRUE(contains_token(result, "\"y\""));
}

TEST(Tokenizer, CharacterLiterals) {
  const auto result = tokenize_text("'\\n' L'x' 'ab'");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.tokens.size(), 3u);
}

TEST(Tokenizer, RawStringAndFollowingLocation) {
  const auto result = tokenize_text("auto s = R\"tag(a )\" b)tag\";\nint x;");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.tokens.back().line, 2u);
}

TEST(Tokenizer, RawStringPrefixes) {
  const auto result = tokenize_text("u8R\"x(hello)x\"");
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(contains_token(result, "u8R\"x(hello)x\""));
}

TEST(Tokenizer, OperatorsUseMaximalMunch) {
  const auto result = tokenize_text("a += b; x <<= 2; p->*q; a <=> b; ...; x >> y;");
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(contains_token(result, "+="));
  EXPECT_TRUE(contains_token(result, "<<="));
  EXPECT_TRUE(contains_token(result, "->*"));
  EXPECT_TRUE(contains_token(result, "<=>"));
  EXPECT_TRUE(contains_token(result, "..."));
  EXPECT_TRUE(contains_token(result, ">>"));
}

TEST(Tokenizer, KeywordsAndIdentifiers) {
  const auto result = tokenize_text(
      "auto concept requires co_await co_return co_yield consteval constinit "
      "char8_t constexpr noexcept nullptr static_assert class template typename _x a2 αβ");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.tokens.front().kind, mila::TokenKind::Keyword);
  EXPECT_EQ(result.tokens.back().kind, mila::TokenKind::Identifier);
}

TEST(Tokenizer, NumericAndUserDefinedLiterals) {
  const auto result = tokenize_text(
      "42 0xff 0b10 07 1'000 1.0 2e3 0x1.fp2 2ull 3.0f 4zu 5UZ 10_ms 3.5_rad \"hi\"_s");
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(contains_token(result, "10_ms"));
}

TEST(Tokenizer, MainFileOnly) {
  const auto result = mila::tokenize_file(kTestDataDir / "include_guard/main.cpp");
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(contains_token(result, "SENTINEL_FROM_HEADER"));
}

TEST(Tokenizer, DirectivesRemainRawAndUnexpanded) {
  const auto result = tokenize_text("#define X(a) \\\n ((a)+1)\n#if 0\nint hidden;\n#endif\n");
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(contains_token(result, "hidden"));
}

TEST(Tokenizer, LocationsAndOffsets) {
  const auto result = tokenize_text("int x;\n");
  ASSERT_TRUE(result.ok);
  ASSERT_EQ(result.tokens.size(), 3u);
  EXPECT_EQ(result.tokens[0].line, 1u);
  EXPECT_EQ(result.tokens[1].column, 5u);
  EXPECT_EQ(result.tokens[1].start_offset, 4u);
  EXPECT_EQ(result.tokens[1].end_offset, 5u);
}

TEST(Tokenizer, CRLFAndNoFinalNewline) {
  const auto result = mila::tokenize_file(kTestDataDir / "crlf_no_newline.cpp");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.tokens.back().spelling, ";");
  EXPECT_EQ(result.tokens.back().line, 2u);
  for (const auto& token : result.tokens) {
    EXPECT_EQ(token.spelling.find('\r'), std::string::npos);
  }
}

TEST(Tokenizer, ResultsAreDeterministic) {
  const auto baseline = mila::tokenize_file(kTestDataDir / "valid_a.cpp");
  for (int i = 0; i < 5; ++i) {
    const auto repeat = mila::tokenize_file(kTestDataDir / "valid_a.cpp");
    ASSERT_EQ(baseline.tokens.size(), repeat.tokens.size());
    for (std::size_t j = 0; j < baseline.tokens.size(); ++j) {
      EXPECT_EQ(baseline.tokens[j].spelling, repeat.tokens[j].spelling);
    }
  }
}

TEST(Tokenizer, MissingAndDirectoryAreRejected) {
  EXPECT_FALSE(mila::tokenize_file(kTestDataDir / "absent.cpp").ok);
  EXPECT_FALSE(mila::tokenize_file(kTestDataDir).ok);
}

TEST(Tokenizer, UnreadableFileIsRejectedWhenPermissionsApply) {
  if (geteuid() == 0) {
    GTEST_SKIP() << "root can read mode-000 files";
  }
  TempFile file{"int x;"};
  std::filesystem::permissions(file.path, std::filesystem::perms::none);
  EXPECT_FALSE(mila::tokenize_file(file.path).ok);
}

TEST(Tokenizer, EmptyAndWhitespaceOnlyDiffer) {
  const auto empty = mila::tokenize_file(kTestDataDir / "empty.cpp");
  EXPECT_TRUE(empty.ok);
  EXPECT_TRUE(empty.is_empty);
  EXPECT_TRUE(empty.tokens.empty());
  EXPECT_FALSE(empty.diagnostics.empty());

  const auto whitespace = tokenize_text(" // comment\n  ");
  EXPECT_TRUE(whitespace.ok);
  EXPECT_FALSE(whitespace.is_empty);
  EXPECT_TRUE(whitespace.tokens.empty());
  EXPECT_TRUE(whitespace.diagnostics.empty());
}

TEST(Tokenizer, InvalidUtf8IsRejected) {
  EXPECT_FALSE(mila::tokenize_file(kTestDataDir / "invalid_utf8.bin.cpp").ok);
}

TEST(Tokenizer, UnterminatedLiteralsAreRejected) {
  EXPECT_FALSE(tokenize_text("const char* s=\"bad\n").ok);
  EXPECT_FALSE(tokenize_text("/* bad").ok);
  EXPECT_FALSE(tokenize_text("R\"x(bad\n").ok);
}

TEST(Tokenizer, SyntaxErrorsRemainWarnings) {
  const auto result = tokenize_text("int f() { int x = 1\n");
  EXPECT_TRUE(result.ok);
  EXPECT_FALSE(result.tokens.empty());
  EXPECT_FALSE(result.diagnostics.empty());
}

TEST(Tokenizer, MissingIncludeIsWarningAndTokensSurvive) {
  const auto result = tokenize_text("#include \"does_not_exist.h\"\nint x;");
  EXPECT_TRUE(result.ok);
  EXPECT_TRUE(contains_token(result, "x"));
  EXPECT_FALSE(result.diagnostics.empty());
}

TEST(Tokenizer, HashErrorMentioningFileNotFoundStillFails) {
  const auto result = tokenize_text("#error 'fake.h' file not found\nint x;");
  EXPECT_FALSE(result.ok);
}

TEST(Tokenizer, HeaderDiagnosticsAreRetainedWithoutLeakingTokens) {
  std::string tmpl = (std::filesystem::temp_directory_path() / "mila_hdr_XXXXXX").string();
  ASSERT_NE(mkdtemp(tmpl.data()), nullptr) << "mkdtemp failed: " << errno;

  const std::filesystem::path dir = tmpl;
  struct DirGuard {
    std::filesystem::path path;
    ~DirGuard() {
      std::error_code ec;
      std::filesystem::remove_all(path, ec);
    }
  } guard{dir};

  auto write_new_file = [](const std::filesystem::path& path, std::string_view content) {
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    ASSERT_GE(fd, 0) << "open failed: " << errno;

    std::size_t written = 0;
    while (written < content.size()) {
      const ssize_t n = write(fd, content.data() + written, content.size() - written);
      if (n < 0 && errno == EINTR) {
        continue;
      }
      ASSERT_GT(n, 0) << "write failed: " << errno;
      written += static_cast<std::size_t>(n);
    }
    close(fd);
  };

  write_new_file(dir / "bad.h", "#error header failure\nint HEADER_SECRET = 1;\n");
  write_new_file(dir / "main.cpp", "#include \"bad.h\"\nint main_var = 2;\n");

  const auto result = mila::tokenize_file(dir / "main.cpp");
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(contains_token(result, "main_var"));
  EXPECT_FALSE(contains_token(result, "HEADER_SECRET"));

  bool saw_header_diag = false;
  for (const auto& diag : result.diagnostics) {
    saw_header_diag |=
        diag.message.find("bad.h") != std::string::npos &&
        diag.message.find("header failure") != std::string::npos;
  }
  EXPECT_TRUE(saw_header_diag);
}
