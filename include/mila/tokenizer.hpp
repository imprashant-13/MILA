#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace mila {

enum class TokenKind {
  Keyword,
  Identifier,
  Literal,
  Punctuator,
  Unknown
};

constexpr const char* to_string(TokenKind kind) noexcept {
  switch (kind) {
    case TokenKind::Keyword:
      return "keyword";
    case TokenKind::Identifier:
      return "identifier";
    case TokenKind::Literal:
      return "literal";
    case TokenKind::Punctuator:
      return "punctuator";
    case TokenKind::Unknown:
      return "unknown";
  }
  return "unknown";
}

struct Diagnostic {
  enum class Severity {
    Warning,
    Error,
    Fatal
  };

  Severity severity = Severity::Warning;
  std::string category;
  unsigned line = 0;
  unsigned column = 0;
  std::string message;
};

struct Token {
  TokenKind kind = TokenKind::Unknown;
  std::string spelling;
  unsigned line = 0;
  unsigned column = 0;
  unsigned start_offset = 0;
  unsigned end_offset = 0;
};

struct TokenizeResult {
  bool ok = false;
  bool is_empty = false;
  std::vector<Token> tokens;
  std::vector<Diagnostic> diagnostics;
  std::string error;
};

TokenizeResult tokenize_file(const std::filesystem::path& path);

}  // namespace mila
