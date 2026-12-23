#pragma once

#include <stdexcept>
#include <string>
#include <vector>

namespace eld::forge {

enum class ErrorKind { Recipe, Target, Selection, Operation, Compilation, Conflict, Publication };

class ForgeError : public std::runtime_error {
public:
    ForgeError(ErrorKind kind, const std::string& message) : std::runtime_error(message), kind_(kind) {}
    ErrorKind kind() const noexcept { return kind_; }
private:
    ErrorKind kind_;
};

struct ValidationIssue {
    ErrorKind kind;
    std::string message;
};

struct Validation {
    std::vector<ValidationIssue> errors;
    bool valid() const { return errors.empty(); }
};

}
