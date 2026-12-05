#include "hy/cv/codec.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include <png.h>
#include <turbojpeg.h>

namespace hy::cv {

// TurboJPEG 3 (the tj3* API) where it is there; TurboJPEG 2 (Debian trixie, Raspberry Pi OS:
// libturbojpeg 2.1) otherwise. TJ_NUMINIT is defined from 3.0 on.
#ifdef TJ_NUMINIT
std::expected<std::vector<std::uint8_t>, std::string> encode_jpeg(const Frame &rgb, int quality)
{
    tjhandle h = tj3Init(TJINIT_COMPRESS);
    if (!h)
        return std::unexpected("jpeg: cannot initialize");
    tj3Set(h, TJPARAM_QUALITY, quality);
    tj3Set(h, TJPARAM_SUBSAMP, TJSAMP_420);
    unsigned char *buf = nullptr;
    size_t size = 0;
    const int rc = tj3Compress8(h, rgb.data.data(), static_cast<int>(rgb.w), 0,
                                static_cast<int>(rgb.h), TJPF_RGB, &buf, &size);
    std::expected<std::vector<std::uint8_t>, std::string> out;
    if (rc != 0)
        out = std::unexpected(std::string("jpeg: ") + tj3GetErrorStr(h));
    else
        out = std::vector<std::uint8_t>(buf, buf + size);
    tj3Free(buf);
    tj3Destroy(h);
    return out;
}

std::expected<Frame, std::string> decode_jpeg(const std::vector<std::uint8_t> &jpeg)
{
    tjhandle h = tj3Init(TJINIT_DECOMPRESS);
    if (!h)
        return std::unexpected("jpeg: cannot initialize");
    std::expected<Frame, std::string> out;
    if (tj3DecompressHeader(h, jpeg.data(), jpeg.size()) != 0) {
        out = std::unexpected(std::string("jpeg: ") + tj3GetErrorStr(h));
    } else {
        Frame f(static_cast<std::size_t>(tj3Get(h, TJPARAM_JPEGWIDTH)),
                static_cast<std::size_t>(tj3Get(h, TJPARAM_JPEGHEIGHT)), 3);
        if (tj3Decompress8(h, jpeg.data(), jpeg.size(), f.data.data(), 0, TJPF_RGB) != 0)
            out = std::unexpected(std::string("jpeg: ") + tj3GetErrorStr(h));
        else
            out = std::move(f);
    }
    tj3Destroy(h);
    return out;
}

#else
std::expected<std::vector<std::uint8_t>, std::string> encode_jpeg(const Frame &rgb, int quality)
{
    tjhandle h = tjInitCompress();
    if (!h)
        return std::unexpected("jpeg: cannot initialize");
    unsigned char *buf = nullptr;
    unsigned long size = 0;
    const int rc =
        tjCompress2(h, rgb.data.data(), static_cast<int>(rgb.w), 0, static_cast<int>(rgb.h),
                    TJPF_RGB, &buf, &size, TJSAMP_420, quality, 0);
    std::expected<std::vector<std::uint8_t>, std::string> out;
    if (rc != 0)
        out = std::unexpected(std::string("jpeg: ") + tjGetErrorStr2(h));
    else
        out = std::vector<std::uint8_t>(buf, buf + size);
    tjFree(buf);
    tjDestroy(h);
    return out;
}

std::expected<Frame, std::string> decode_jpeg(const std::vector<std::uint8_t> &jpeg)
{
    tjhandle h = tjInitDecompress();
    if (!h)
        return std::unexpected("jpeg: cannot initialize");
    std::expected<Frame, std::string> out;
    int w = 0, hgt = 0, subsamp = 0, colorspace = 0;
    if (tjDecompressHeader3(h, jpeg.data(), static_cast<unsigned long>(jpeg.size()), &w, &hgt,
                            &subsamp, &colorspace) != 0) {
        out = std::unexpected(std::string("jpeg: ") + tjGetErrorStr2(h));
    } else {
        Frame f(static_cast<std::size_t>(w), static_cast<std::size_t>(hgt), 3);
        if (tjDecompress2(h, jpeg.data(), static_cast<unsigned long>(jpeg.size()), f.data.data(), w,
                          0, hgt, TJPF_RGB, 0) != 0)
            out = std::unexpected(std::string("jpeg: ") + tjGetErrorStr2(h));
        else
            out = std::move(f);
    }
    tjDestroy(h);
    return out;
}
#endif

std::expected<void, std::string> save_image(const Image &img, const std::string &path)
{
    auto f = Frame::from_image(img);
    if (!f)
        return std::unexpected(f.error());
    const std::filesystem::path p(path);
    if (p.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
        if (ec)
            return std::unexpected(p.parent_path().string() + ": " + ec.message());
    }
    const Frame rgb = f->to_rgb(0);
    std::string ext = p.extension().string();
    for (char &c : ext)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext == ".png") {
        png_image png{};
        png.version = PNG_IMAGE_VERSION;
        png.width = static_cast<png_uint_32>(rgb.w);
        png.height = static_cast<png_uint_32>(rgb.h);
        png.format = PNG_FORMAT_RGB;
        if (!png_image_write_to_file(&png, path.c_str(), 0, rgb.data.data(), 0, nullptr))
            return std::unexpected(path + ": " + png.message);
        return {};
    }
    if (ext != ".jpg" && ext != ".jpeg")
        return std::unexpected(path + ": unsupported image format (use .jpg or .png)");
    auto jpeg = encode_jpeg(rgb, 75);
    if (!jpeg)
        return std::unexpected(path + ": " + jpeg.error());
    FILE *file = std::fopen(path.c_str(), "wb");
    if (!file)
        return std::unexpected(path + ": " + std::strerror(errno));
    const bool ok = std::fwrite(jpeg->data(), 1, jpeg->size(), file) == jpeg->size();
    std::fclose(file);
    if (!ok)
        return std::unexpected(path + ": write failed");
    return {};
}

} // namespace hy::cv
