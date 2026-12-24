#pragma once

#include "update.hpp"
#include <functional>

namespace pbt::update_transport {

// Empty responses represent transport or HTTP errors. Tests supply an offline transport.
using Fetch = std::function<std::string(const wchar_t* host, const std::wstring& path,
                                        std::size_t limit, bool json, const std::atomic_bool* stop)>;

UpdateResult check(const Fetch& fetch, const std::atomic_bool* stop = nullptr);
std::string download(const UpdateResult& release, std::wstring& error,
                     const Fetch& fetch, const std::atomic_bool* stop = nullptr);

} // namespace pbt::update_transport
