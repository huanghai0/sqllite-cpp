#pragma once

#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace sqllite {

class Status {
public:
  static Status ok()
  {
    return Status(true, {});
  }

  static Status error(std::string message)
  {
    return Status(false, std::move(message));
  }

  [[nodiscard]] bool isOk() const
  {
    return ok_;
  }

  [[nodiscard]] const std::string& message() const
  {
    return message_;
  }

  explicit operator bool() const
  {
    return isOk();
  }

private:
  Status(bool ok, std::string message)
    : ok_(ok)
    , message_(std::move(message))
  {
  }

  bool ok_;
  std::string message_;
};

template <typename T>
class Result {
public:
  static Result success(T value)
  {
    return Result(Status::ok(), std::move(value));
  }

  static Result failure(std::string message)
  {
    return Result(Status::error(std::move(message)), std::nullopt);
  }

  [[nodiscard]] bool isOk() const
  {
    return status_.isOk();
  }

  [[nodiscard]] const Status& status() const
  {
    return status_;
  }

  [[nodiscard]] const std::string& error() const
  {
    return status_.message();
  }

  T& value()
  {
    if (!value_.has_value()) {
      throw std::logic_error("attempted to access failed Result");
    }

    return *value_;
  }

  const T& value() const
  {
    if (!value_.has_value()) {
      throw std::logic_error("attempted to access failed Result");
    }

    return *value_;
  }

private:
  Result(Status status, std::optional<T> value)
    : status_(std::move(status))
    , value_(std::move(value))
  {
  }

  Status status_;
  std::optional<T> value_;
};

} // namespace sqllite
