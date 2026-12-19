#pragma once

// Replace these HTTPS origins in your private build. Do not add trailing slashes.
namespace Sites {
inline constexpr auto team = "https://team.example.invalid";
inline constexpr auto manage = "https://manage.example.invalid";
inline constexpr auto shared = "https://files.example.invalid";
} // namespace Sites
