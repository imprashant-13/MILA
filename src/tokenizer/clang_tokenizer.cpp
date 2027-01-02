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

struct ClangString {
  CXString value;
  ~ClangString() { clang_disposeString(value); }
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
    if (data) clang_disposeTokens(tu, data, count);
  }
};

// Only match "#include" / "#include_next" lines so "#error" cannot be downgraded.
bool is_include_line(std::string_view source, unsigned target_line) {
  if (target_line == 0) return false;
  std::size_t pos = 0;
  for (unsigned line = 1; line < target_line; ++line) {
    pos = source.find('\n', pos);
    if (pos == std::string_view::npos) return false;
    ++pos;
  }
  while (pos < source.size() && (source[pos] == ' ' || source[pos] == '\t' || source[pos] == '\r')) ++pos;
  if (pos >= source.size() || source[pos++] != '#') return false;
  while (pos < source.size() && (source[pos] == ' ' || source[pos] == '\t')) ++pos;
  if (source.compare(pos, 7, "include") != 0) return false;
  pos += 7;
  if (pos < source.size() && source.compare(pos, 5, "_next") == 0) pos += 5;
  return pos == source.size() || std::string_view(" \t\"<").find(source[pos]) != std::string_view::npos;
}

bool is_valid_utf8(std::string_view text) {
  for (std::size_t i = 0; i < text.size();) {
    const auto b = static_cast<unsigned char>(text[i]);
    if (b == 0) return false;
    if (b < 0x80) {
      ++i;
      continue;
    }
    unsigned width = (b >= 0xC2 && b <= 0xDF) ? 2 : (b >= 0xE0 && b <= 0xEF) ? 3 : (b >= 0xF0 && b <= 0xF4) ? 4 : 0;
    if (!width || i + width > text.size()) return false;
    std::uint32_t cp = b & ((1u << (7 - width)) - 1);
    for (unsigned j = 1; j < width; ++j) {
      const auto c = static_cast<unsigned char>(text[i + j]);
      if ((c & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (c & 0x3F);
    }
    if ((width == 3 && cp < 0x800) || (width == 4 && cp < 0x10000) ||
        (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) {
      return false;
    }
    i += width;
  }
  return true;
}

TokenKind map_token_kind(CXToken token) {
  switch (clang_getTokenKind(token)) {
    case CXToken_Identifier: return TokenKind::Identifier;
    case CXToken_Keyword: return TokenKind::Keyword;
    case CXToken_Literal: return TokenKind::Literal;
    case CXToken_Punctuation: return TokenKind::Punctuator;
    default: return TokenKind::Unknown;
  }
}

bool exceeds_limit(std::uintmax_t size) {
  return size > kMaxSourceBytes || size > std::numeric_limits<unsigned>::max();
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
  const auto expected = std::filesystem::file_size(path, ec);
  if (ec) {
    result.error = "cannot determine file size";
    return result;
  }
  if (exceeds_limit(expected)) {
    result.error = "file exceeds maximum supported size (64 MiB)";
    return result;
  }

  std::ifstream input(path, std::ios::binary);
  if (!input) {
    result.error = "file is not readable";
    return result;
  }
  std::string bytes;
  bytes.reserve(static_cast<std::size_t>(expected));
  std::array<char, 8192> chunk{};
  while (input.read(chunk.data(), static_cast<std::streamsize>(chunk.size())) || input.gcount() > 0) {
    const auto got = static_cast<std::size_t>(input.gcount());
    if (exceeds_limit(bytes.size() + got)) {
      result.error = "file exceeds maximum supported size (64 MiB)";
      return result;
    }
    bytes.append(chunk.data(), got);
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

  const std::string path_str = std::filesystem::absolute(path, ec).string();
  if (ec) {
    result.error = "cannot resolve file path";
    return result;
  }

  std::unique_ptr<void, decltype(&clang_disposeIndex)> index(clang_createIndex(0, 0), clang_disposeIndex);
  if (!index) {
    result.error = "cannot create Clang index";
    return result;
  }

  constexpr const char* kClangArgs[] = {"-std=c++23", "-x", "c++"};
  // Pass already-validated bytes via CXUnsavedFile to avoid TOCTOU re-reads.
  CXUnsavedFile unsaved{path_str.c_str(), bytes.data(), static_cast<unsigned long>(bytes.size())};
  CXTranslationUnit raw_tu = nullptr;
  const auto parse_err = clang_parseTranslationUnit2(
      index.get(), path_str.c_str(), kClangArgs, 3, &unsaved, 1, CXTranslationUnit_None, &raw_tu);
  std::unique_ptr<CXTranslationUnitImpl, decltype(&clang_disposeTranslationUnit)> tu_owner(
      raw_tu, clang_disposeTranslationUnit);
  if (parse_err != CXError_Success || !tu_owner) {
    result.error = "Clang could not parse translation unit";
    return result;
  }

  CXFile main_file = clang_getFile(tu_owner.get(), path_str.c_str());
  if (!main_file) {
    result.error = "Clang could not locate the main file";
    return result;
  }
  std::size_t file_size = 0;
  if (!clang_getFileContents(tu_owner.get(), main_file, &file_size)) {
    result.error = "Clang could not read the main file contents";
    return result;
  }
  if (file_size > std::numeric_limits<unsigned>::max()) {
    result.error = "file exceeds Clang offset limit";
    return result;
  }

  bool hard_error = false;
  for (unsigned i = 0, n = clang_getNumDiagnostics(tu_owner.get()); i < n; ++i) {
    std::unique_ptr<void, decltype(&clang_disposeDiagnostic)> diag(
        clang_getDiagnostic(tu_owner.get(), i), clang_disposeDiagnostic);
    if (!diag) continue;

    CXFile diag_file = nullptr;
    unsigned line = 0, col = 0, offset = 0;
    clang_getFileLocation(clang_getDiagnosticLocation(diag.get()), &diag_file, &line, &col, &offset);
    const std::string category = ClangString{clang_getDiagnosticCategoryText(diag.get())}.get();
    std::string message = ClangString{clang_getDiagnosticSpelling(diag.get())}.get();
    const auto sev = clang_getDiagnosticSeverity(diag.get());

    if (diag_file && !clang_File_isEqual(diag_file, main_file)) {
      message = ClangString{clang_getFileName(diag_file)}.get() + ": " + message;
      result.diagnostics.push_back({Diagnostic::Severity::Warning, category, line, col, std::move(message)});
      continue;
    }

    const bool is_lex = category == "Lexical or Preprocessor Issue";
    const bool is_user = category == "User-Defined Issue";
    const bool missing_hdr = is_lex && sev == CXDiagnostic_Fatal && message.size() > 17 &&
                             message.front() == '\'' && message.ends_with("' file not found") &&
                             is_include_line(bytes, line);
    const bool unterminated = is_lex && sev == CXDiagnostic_Warning &&
                              message.starts_with("missing terminating ") &&
                              message.ends_with(" character");
    const bool fatal = (is_lex && ((sev >= CXDiagnostic_Error && !missing_hdr) || unterminated)) ||
                       (is_user && sev >= CXDiagnostic_Error);
    const auto shown = fatal ? (sev >= CXDiagnostic_Fatal ? Diagnostic::Severity::Fatal : Diagnostic::Severity::Error)
                             : Diagnostic::Severity::Warning;
    result.diagnostics.push_back({shown, category, line, col, message});
    if (fatal && !hard_error) {
      result.error = message;
      hard_error = true;
    }
  }
  if (hard_error) return result;
  if (file_size == 0) {
    result.ok = true;
    return result;
  }

  const auto start = clang_getLocationForOffset(tu_owner.get(), main_file, 0);
  const auto end = clang_getLocationForOffset(tu_owner.get(), main_file, static_cast<unsigned>(file_size));
  ClangTokens tokens{nullptr, 0, tu_owner.get()};
  clang_tokenize(tu_owner.get(), clang_getRange(start, end), &tokens.data, &tokens.count);
  result.tokens.reserve(tokens.count);

  for (unsigned i = 0; i < tokens.count; ++i) {
    const CXToken tok = tokens.data[i];
    if (clang_getTokenKind(tok) == CXToken_Comment) continue;
    Token out{map_token_kind(tok), ClangString{clang_getTokenSpelling(tu_owner.get(), tok)}.get(), 0, 0, 0, 0};
    CXFile tok_file = nullptr;
    clang_getFileLocation(clang_getTokenLocation(tu_owner.get(), tok), &tok_file, &out.line, &out.column, &out.start_offset);
    clang_getFileLocation(clang_getRangeEnd(clang_getTokenExtent(tu_owner.get(), tok)), nullptr, nullptr, nullptr, &out.end_offset);
    if (tok_file && clang_File_isEqual(tok_file, main_file)) result.tokens.push_back(std::move(out));
  }
  result.ok = true;
  return result;
}

}  // namespace mila
