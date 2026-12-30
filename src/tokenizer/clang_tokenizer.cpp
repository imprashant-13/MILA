#include "mila/tokenizer.hpp"

#include <clang-c/Index.h>

#include <array>
#include <cstdint>
#include <fstream>
#include <limits>
#include <memory>
#include <string_view>
#include <utility>

namespace mila {
namespace {

constexpr std::uintmax_t kMaxSourceBytes = 64ULL * 1024 * 1024;

struct IndexDeleter {
  void operator()(void* ptr) const {
    clang_disposeIndex(static_cast<CXIndex>(ptr));
  }
};

struct TranslationUnitDeleter {
  void operator()(void* ptr) const {
    clang_disposeTranslationUnit(static_cast<CXTranslationUnit>(ptr));
  }
};

struct ClangString {
  CXString value;

  ~ClangString() {
    clang_disposeString(value);
  }

  std::string get() const {
    const char* text = clang_getCString(value);
    return text ? text : "";
  }
};

struct ClangTokens {
  CXToken* data = nullptr;
  unsigned count = 0;
  CXTranslationUnit tu = nullptr;

  ~ClangTokens() {
    if (data) {
      clang_disposeTokens(tu, data, count);
    }
  }
};

struct ClangDiagnostic {
  CXDiagnostic value = nullptr;

  ~ClangDiagnostic() {
    if (value) {
      clang_disposeDiagnostic(value);
    }
  }
};

// Only treat "#include" / "#include_next" lines as missing-header diagnostics so "#error" cannot be masked.
bool is_include_line(std::string_view source, unsigned target_line) {
  if (target_line == 0) {
    return false;
  }

  std::size_t pos = 0;
  for (unsigned line = 1; line < target_line; ++line) {
    pos = source.find('\n', pos);
    if (pos == std::string_view::npos) {
      return false;
    }
    ++pos;
  }

  while (pos < source.size() && (source[pos] == ' ' || source[pos] == '\t' || source[pos] == '\r')) {
    ++pos;
  }
  if (pos >= source.size() || source[pos] != '#') {
    return false;
  }
  ++pos;

  while (pos < source.size() && (source[pos] == ' ' || source[pos] == '\t')) {
    ++pos;
  }
  if (source.compare(pos, 7, "include") != 0) {
    return false;
  }
  pos += 7;

  if (pos < source.size() && source.compare(pos, 5, "_next") == 0) {
    pos += 5;
  }

  return pos == source.size() || source[pos] == ' ' || source[pos] == '\t' ||
         source[pos] == '"' || source[pos] == '<';
}

bool is_valid_utf8(std::string_view text) {
  for (std::size_t i = 0; i < text.size();) {
    const auto first = static_cast<unsigned char>(text[i]);
    if (first == 0) {
      return false;
    }
    if (first < 0x80) {
      ++i;
      continue;
    }

    unsigned width = 0;
    std::uint32_t codepoint = 0;
    if (first >= 0xC2 && first <= 0xDF) {
      width = 2;
      codepoint = first & 0x1F;
    } else if (first >= 0xE0 && first <= 0xEF) {
      width = 3;
      codepoint = first & 0x0F;
    } else if (first >= 0xF0 && first <= 0xF4) {
      width = 4;
      codepoint = first & 0x07;
    } else {
      return false;
    }

    if (i + width > text.size()) {
      return false;
    }

    for (unsigned j = 1; j < width; ++j) {
      const auto cont = static_cast<unsigned char>(text[i + j]);
      if ((cont & 0xC0) != 0x80) {
        return false;
      }
      codepoint = (codepoint << 6) | (cont & 0x3F);
    }

    const bool overlong = (width == 3 && codepoint < 0x800) || (width == 4 && codepoint < 0x10000);
    const bool surrogate = codepoint >= 0xD800 && codepoint <= 0xDFFF;
    if (overlong || surrogate || codepoint > 0x10FFFF) {
      return false;
    }

    i += width;
  }

  return true;
}

TokenKind map_token_kind(CXToken token) {
  switch (clang_getTokenKind(token)) {
    case CXToken_Identifier:
      return TokenKind::Identifier;
    case CXToken_Keyword:
      return TokenKind::Keyword;
    case CXToken_Literal:
      return TokenKind::Literal;
    case CXToken_Punctuation:
      return TokenKind::Punctuator;
    default:
      return TokenKind::Unknown;
  }
}

}  // namespace

TokenizeResult tokenize_file(const std::filesystem::path& path) {
  TokenizeResult result;
  std::error_code ec;

  if (!std::filesystem::exists(path, ec) || ec) {
    result.error = "file does not exist";
    return result;
  }
  if (!std::filesystem::is_regular_file(path, ec) || ec) {
    result.error = "path is not a regular file";
    return result;
  }

  const auto expected_size = std::filesystem::file_size(path, ec);
  if (ec) {
    result.error = "cannot determine file size";
    return result;
  }
  if (expected_size > kMaxSourceBytes || expected_size > std::numeric_limits<unsigned>::max()) {
    result.error = "file exceeds maximum supported size (64 MiB)";
    return result;
  }

  std::ifstream input(path, std::ios::binary);
  if (!input) {
    result.error = "file is not readable";
    return result;
  }

  std::string bytes;
  bytes.reserve(static_cast<std::size_t>(expected_size));
  std::array<char, 8192> chunk{};

  while (input) {
    input.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
    const auto got = input.gcount();
    if (got <= 0) {
      break;
    }

    const std::size_t new_size = bytes.size() + static_cast<std::size_t>(got);
    if (new_size > kMaxSourceBytes || new_size > std::numeric_limits<unsigned>::max()) {
      result.error = "file exceeds maximum supported size (64 MiB)";
      return result;
    }
    bytes.append(chunk.data(), static_cast<std::size_t>(got));
  }

  if (input.bad()) {
    result.error = "error reading file";
    return result;
  }

  if (bytes.empty()) {
    result.ok = true;
    result.is_empty = true;
    result.diagnostics.push_back({Diagnostic::Severity::Warning, "Input", 0, 0, "empty file"});
    return result;
  }

  if (!is_valid_utf8(bytes)) {
    result.error = "file contains NUL or invalid UTF-8 bytes";
    return result;
  }

  const std::string path_string = std::filesystem::absolute(path, ec).string();
  if (ec) {
    result.error = "cannot resolve file path";
    return result;
  }

  std::unique_ptr<void, IndexDeleter> index(clang_createIndex(0, 0));
  if (!index) {
    result.error = "cannot create Clang index";
    return result;
  }

  constexpr const char* kClangArgs[] = {"-std=c++23", "-x", "c++"};

  // Pass the already-validated buffer so libclang parses the exact bytes we checked (no TOCTOU).
  CXUnsavedFile unsaved{path_string.c_str(), bytes.data(), static_cast<unsigned long>(bytes.size())};
  CXTranslationUnit raw_tu = nullptr;
  const auto parse_error = clang_parseTranslationUnit2(
      static_cast<CXIndex>(index.get()),
      path_string.c_str(),
      kClangArgs,
      3,
      &unsaved,
      1,
      CXTranslationUnit_None,
      &raw_tu);

  std::unique_ptr<void, TranslationUnitDeleter> tu_owner(raw_tu);
  if (parse_error != CXError_Success || !tu_owner) {
    result.error = "Clang could not parse translation unit";
    return result;
  }

  auto tu = static_cast<CXTranslationUnit>(tu_owner.get());
  CXFile main_file = clang_getFile(tu, path_string.c_str());
  if (!main_file) {
    result.error = "Clang could not locate the main file";
    return result;
  }

  std::size_t file_size = 0;
  if (!clang_getFileContents(tu, main_file, &file_size)) {
    result.error = "Clang could not read the main file contents";
    return result;
  }
  if (file_size > std::numeric_limits<unsigned>::max()) {
    result.error = "file exceeds Clang offset limit";
    return result;
  }

  bool hard_error = false;
  const unsigned diagnostic_count = clang_getNumDiagnostics(tu);

  for (unsigned i = 0; i < diagnostic_count; ++i) {
    ClangDiagnostic diag{clang_getDiagnostic(tu, i)};
    if (!diag.value) {
      continue;
    }

    CXSourceLocation loc = clang_getDiagnosticLocation(diag.value);
    CXFile diag_file = nullptr;
    unsigned line = 0;
    unsigned column = 0;
    unsigned offset = 0;
    clang_getFileLocation(loc, &diag_file, &line, &column, &offset);

    ClangString cat_text{clang_getDiagnosticCategoryText(diag.value)};
    ClangString msg_text{clang_getDiagnosticSpelling(diag.value)};
    const std::string category = cat_text.get();
    std::string message = msg_text.get();
    const auto severity = clang_getDiagnosticSeverity(diag.value);

    const bool in_main_file = !diag_file || clang_File_isEqual(diag_file, main_file);
    if (!in_main_file) {
      ClangString diag_name{clang_getFileName(diag_file)};
      message = diag_name.get() + ": " + message;
      result.diagnostics.push_back({Diagnostic::Severity::Warning, category, line, column, std::move(message)});
      continue;
    }

    const bool is_lexical = category == "Lexical or Preprocessor Issue";
    const bool is_user_defined = category == "User-Defined Issue";
    const bool is_missing_header =
        is_lexical &&
        severity == CXDiagnostic_Fatal &&
        message.size() > 17 &&
        message.front() == '\'' &&
        message.ends_with("' file not found") &&
        is_include_line(bytes, line);
    const bool is_unterminated =
        is_lexical &&
        severity == CXDiagnostic_Warning &&
        message.starts_with("missing terminating ") &&
        message.ends_with(" character");

    const bool fatal =
        (is_lexical && ((severity >= CXDiagnostic_Error && !is_missing_header) || is_unterminated)) ||
        (is_user_defined && severity >= CXDiagnostic_Error);

    const auto shown_severity = fatal
        ? (severity >= CXDiagnostic_Fatal ? Diagnostic::Severity::Fatal : Diagnostic::Severity::Error)
        : Diagnostic::Severity::Warning;

    result.diagnostics.push_back({shown_severity, category, line, column, message});
    if (fatal && !hard_error) {
      result.error = message;
      hard_error = true;
    }
  }

  if (hard_error) {
    return result;
  }
  if (file_size == 0) {
    result.ok = true;
    return result;
  }

  const CXSourceLocation start = clang_getLocationForOffset(tu, main_file, 0);
  const CXSourceLocation end = clang_getLocationForOffset(tu, main_file, static_cast<unsigned>(file_size));

  ClangTokens tokens{nullptr, 0, tu};
  clang_tokenize(tu, clang_getRange(start, end), &tokens.data, &tokens.count);
  result.tokens.reserve(tokens.count);

  for (unsigned i = 0; i < tokens.count; ++i) {
    const CXToken token = tokens.data[i];
    if (clang_getTokenKind(token) == CXToken_Comment) {
      continue;
    }

    ClangString spelling{clang_getTokenSpelling(tu, token)};
    Token out;
    out.kind = map_token_kind(token);
    out.spelling = spelling.get();

    CXFile token_file = nullptr;
    clang_getFileLocation(clang_getTokenLocation(tu, token), &token_file, &out.line, &out.column, &out.start_offset);
    clang_getFileLocation(clang_getRangeEnd(clang_getTokenExtent(tu, token)), nullptr, nullptr, nullptr, &out.end_offset);

    if (token_file && clang_File_isEqual(token_file, main_file)) {
      result.tokens.push_back(std::move(out));
    }
  }

  result.ok = true;
  return result;
}

}  // namespace mila
