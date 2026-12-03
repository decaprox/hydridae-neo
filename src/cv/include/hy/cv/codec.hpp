// JPEG (libjpeg-turbo) and PNG (libpng) for image.save and video.
#pragma once

#include <expected>
#include <string>
#include <vector>

#include "hy/cv/frame.hpp"

namespace hy::cv {

/// An RGB frame (3 channels, RGB order) as JPEG.
std::expected<std::vector<std::uint8_t>, std::string> encode_jpeg(const Frame &rgb, int quality);
/// Decodes a JPEG into RGB (tests).
std::expected<Frame, std::string> decode_jpeg(const std::vector<std::uint8_t> &jpeg);
/// Saves by extension: .jpg/.jpeg (quality 75) or .png; creates the directory.
std::expected<void, std::string> save_image(const Image &img, const std::string &path);

} // namespace hy::cv
