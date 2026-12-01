#pragma once

#include <format>
#include <string>
#include <string_view>

namespace ss::log {

enum class Level { Debug = 0, Info = 1, Warn = 2, Error = 3 };

// Opens (truncates) the log file. Falls back to %TEMP% if the path is not writable.
void open(const std::wstring& path, Level minLevel);
void setLevel(Level minLevel);
bool enabled(Level lvl);
void write(Level lvl, std::string_view msg);

template <class... A>
void debug(std::format_string<A...> f, A&&... a) {
    if (enabled(Level::Debug)) write(Level::Debug, std::format(f, std::forward<A>(a)...));
}
template <class... A>
void info(std::format_string<A...> f, A&&... a) {
    if (enabled(Level::Info)) write(Level::Info, std::format(f, std::forward<A>(a)...));
}
template <class... A>
void warn(std::format_string<A...> f, A&&... a) {
    if (enabled(Level::Warn)) write(Level::Warn, std::format(f, std::forward<A>(a)...));
}
template <class... A>
void error(std::format_string<A...> f, A&&... a) {
    write(Level::Error, std::format(f, std::forward<A>(a)...));
}

} // namespace ss::log
