/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "image_preview.h"

#include <cstdlib>
#include <fstream>
#include <string_view>
#include <system_error>
#include <sys/wait.h>

namespace app {
namespace {

std::string shell_quote(std::string_view value) {
    std::string quoted;
    quoted.reserve(value.size() + 2);
    quoted.push_back('\'');
    for (const char character : value) {
        if (character == '\'') {
            quoted.append("'\\''");
        }
        else {
            quoted.push_back(character);
        }
    }
    quoted.push_back('\'');
    return quoted;
}

int system_exit_code(const std::string& command) {
    const int status = std::system(command.c_str());
    if (status == -1) {
        return -1;
    }
#if defined(_WIN32)
    return status;
#else
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status)) {
        return 128 + WTERMSIG(status);
    }
    return status;
#endif
}

} // namespace

bool render_letterboxed_preview(const std::filesystem::path& input_image,
                                const std::filesystem::path& output_raw,
                                int canvas_width,
                                int canvas_height,
                                std::vector<uint8_t>& buffer,
                                std::string& error) {
    error.clear();

    if (canvas_width <= 0 || canvas_height <= 0) {
        error = "Invalid preview dimensions";
        return false;
    }

    std::error_code filesystem_error;
    std::filesystem::create_directories(output_raw.parent_path(), filesystem_error);
    if (filesystem_error) {
        error = "Unable to create preview directory: " + filesystem_error.message();
        return false;
    }

    const auto command =
        "python3 -c "
        "'from PIL import Image, ImageOps; import sys; "
        "src=sys.argv[1]; dst=sys.argv[2]; max_w=int(sys.argv[3]); max_h=int(sys.argv[4]); "
        "img=Image.open(src); img=ImageOps.exif_transpose(img).convert(\"RGBA\"); "
        "resample=Image.Resampling.LANCZOS if hasattr(Image, \"Resampling\") else Image.LANCZOS; "
        "img.thumbnail((max_w, max_h), resample); "
        "canvas=Image.new(\"RGBA\", (max_w, max_h), (0, 0, 0, 255)); "
        "canvas.paste(img, ((max_w - img.width) // 2, (max_h - img.height) // 2)); "
        "r, g, b, a = canvas.split(); "
        "bgra = Image.merge(\"RGBA\", (b, g, r, a)); "
        "open(dst, \"wb\").write(bgra.tobytes())' "
        + shell_quote(input_image.string()) +
        " " + shell_quote(output_raw.string()) +
        " " + std::to_string(canvas_width) +
        " " + std::to_string(canvas_height);

    const int exit_code = system_exit_code(command);
    if (exit_code != 0) {
        error = "Thumbnail generation failed with code " + std::to_string(exit_code);
        return false;
    }

    if (!std::filesystem::exists(output_raw, filesystem_error) || filesystem_error) {
        error = "Thumbnail output was not created";
        return false;
    }

    const auto expected_size = static_cast<std::size_t>(canvas_width) *
                               static_cast<std::size_t>(canvas_height) * 4U;
    buffer.assign(expected_size, 0);
    std::ifstream raw_file(output_raw, std::ios::binary);
    if (!raw_file) {
        error = "Unable to open preview buffer";
        return false;
    }
    raw_file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
    if (raw_file.gcount() != static_cast<std::streamsize>(buffer.size())) {
        error = "Preview buffer size mismatch";
        return false;
    }

    return true;
}

} // namespace app
