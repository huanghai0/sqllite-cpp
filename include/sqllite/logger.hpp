#pragma once

#include <spdlog/spdlog.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/sinks/basic_file_sink.h>

#include <filesystem>

namespace sqllite {

inline void initLogger()
{
  auto logsDir = std::filesystem::path("logs");
  if (!std::filesystem::exists(logsDir)) {
    std::filesystem::create_directories(logsDir);
  }

  auto consoleSink = std::make_shared<spdlog::sinks::stderr_color_sink_mt>();
  consoleSink->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%n] [%^%l%$] %v");

  auto fileSink = std::make_shared<spdlog::sinks::basic_file_sink_mt>((logsDir / "sqllite.log").string(), false);
  fileSink->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%n] [%^%l%$] %v");

  std::vector<spdlog::sink_ptr> sinks { consoleSink, fileSink };

  auto logger = std::make_shared<spdlog::logger>("sqllite", sinks.begin(), sinks.end());
  logger->set_level(spdlog::level::debug);
  logger->flush_on(spdlog::level::trace);
  spdlog::register_logger(logger);
  spdlog::set_default_logger(logger);
}

} // namespace sqllite

#define SQLLITE_LOG_TRACE(...) spdlog::trace(__VA_ARGS__)
#define SQLLITE_LOG_DEBUG(...) spdlog::debug(__VA_ARGS__)
#define SQLLITE_LOG_INFO(...)  spdlog::info(__VA_ARGS__)
#define SQLLITE_LOG_WARN(...)  spdlog::warn(__VA_ARGS__)
#define SQLLITE_LOG_ERROR(...) spdlog::error(__VA_ARGS__)
