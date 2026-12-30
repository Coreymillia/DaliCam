/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

#include "image_metadata.h"

namespace app {
class Settings;
struct SyncState;
}

namespace platform::webui {

class ImageViewerServer {
public:
    struct HttpRequest {
        std::string method;
        std::string path;
        std::unordered_map<std::string, std::string> headers;
        std::string body;
    };

    ImageViewerServer(std::filesystem::path camera_dir,
                      std::filesystem::path generated_dir,
                      std::filesystem::path uploads_dir,
                      std::filesystem::path settings_path,
                      std::filesystem::path state_path,
                      uint16_t port = 8080);
    ~ImageViewerServer();

    ImageViewerServer(const ImageViewerServer&) = delete;
    ImageViewerServer& operator=(const ImageViewerServer&) = delete;

    bool start(std::string& error);
    void stop();

    bool running() const noexcept;
    uint16_t port() const noexcept;

private:
    struct ImageInfo {
        std::filesystem::path path;
        std::string filename;
        uintmax_t size_bytes{0};
        int width{-1};
        int height{-1};
        std::filesystem::file_time_type modified_at{};
    };

    struct VideoInfo {
        std::filesystem::path path;
        std::string filename;
        uintmax_t size_bytes{0};
        std::filesystem::file_time_type modified_at{};
    };

    enum class Source {
        Camera,
        Generated,
        Uploads,
    };

    struct LatestImage {
        Source source;
        ImageInfo image;
    };

    struct Route {
        Source source;
        bool raw{false};
        bool download{false};
        bool delete_request{false};
        bool thumb{false};
        std::optional<std::string> filename;
    };

    std::filesystem::path source_dir(Source source) const;
    std::string source_label(Source source) const;
    std::vector<ImageInfo> list_images(Source source) const;
    std::optional<ImageInfo> latest_image(Source source) const;
    std::optional<ImageInfo> image_by_name(Source source, std::string_view filename) const;
    std::optional<LatestImage> latest_image_any() const;
    std::vector<VideoInfo> list_videos() const;
    std::optional<std::filesystem::path> video_file_by_name(std::string_view filename) const;
    void refresh_video_jobs() const;

    bool handle_client(int client_fd);
    void run();

    static bool send_redirect(int client_fd,
                              std::string_view location,
                              std::string_view set_cookie = {});
    std::string build_login_page(std::optional<std::string> message = std::nullopt) const;
    std::string request_session_token(const HttpRequest& request) const;
    bool is_authenticated(const HttpRequest& request);
    std::string create_session();
    static bool same_origin_request(const HttpRequest& request);
    bool login_is_blocked(const std::string& address) const;
    void record_login_failure(const std::string& address);
    void clear_login_failures(const std::string& address);

    static bool read_request(int client_fd, HttpRequest& request, std::string& error);
    static std::string strip_query(std::string path);
    static std::optional<Route> parse_route(std::string_view path);
    static bool send_all(int client_fd, std::string_view data);
    static bool send_text(int client_fd,
                          int status_code,
                          std::string_view status_text,
                          std::string_view content_type,
                          std::string_view body);
    static bool send_file(int client_fd,
                          const std::filesystem::path& path,
                          std::string_view content_type,
                          std::string& error,
                          std::string_view extra_headers = {});
    static std::string html_escape(std::string_view text);
    static std::string content_type_for_path(const std::filesystem::path& path);
    static bool read_jpeg_dimensions(const std::filesystem::path& path,
                                     int& width,
                                     int& height,
                                     std::string& error);
    static bool read_png_dimensions(const std::filesystem::path& path,
                                    int& width,
                                    int& height,
                                    std::string& error);
    static std::string format_bytes(uintmax_t size);

    app::Settings load_settings_snapshot() const;
    std::optional<LatestImage> current_image_from_state() const;
    void write_sync_state(const std::optional<LatestImage>& latest,
                          std::string_view mode) const;
    std::string build_state_json(const app::SyncState& state,
                                 const std::optional<LatestImage>& current) const;
    static std::string source_key(Source source);
    std::string build_settings_page(const app::Settings& settings,
                                    const std::optional<LatestImage>& latest,
                                    std::optional<std::string> message,
                                    const std::optional<platform::image_metadata::ImageMetadata>& remix = std::nullopt,
                                    std::string_view remix_filename = {}) const;
    std::string build_page(Source source,
                           std::optional<std::string> selected_filename,
                           std::optional<std::string> message = std::nullopt,
                           std::optional<std::string> selected_day = std::nullopt) const;
    std::string build_listings_state_json() const;
    std::string build_listings_page() const;
    std::string build_chat_state_json() const;
    std::string build_game_bot_state_json() const;
    std::string build_adventure_gallery_page() const;
    std::string build_chatbot_page() const;
    std::string build_videos_state_json() const;
    std::string build_videos_page() const;
    std::string build_video_gallery_page(std::optional<std::string> message = std::nullopt) const;
    std::string build_games_page(std::optional<std::string> message = std::nullopt) const;
    std::string build_autobot_page(std::optional<std::string> message = std::nullopt) const;

    std::filesystem::path camera_dir_;
    std::filesystem::path generated_dir_;
    std::filesystem::path adventures_dir_;
    std::filesystem::path uploads_dir_;
    std::filesystem::path settings_path_;
    std::filesystem::path state_path_;
    std::filesystem::path listings_dir_;
    std::filesystem::path chat_dir_;
    std::filesystem::path videos_dir_;
    uint16_t port_;
    int listen_fd_{-1};
    std::atomic_bool running_{false};
    std::atomic_bool stop_requested_{false};
    std::thread worker_;
    struct LoginThrottle {
        int failures{0};
        std::int64_t blocked_until{0};
    };
    std::unordered_map<std::string, std::int64_t> sessions_;
    std::unordered_map<std::string, LoginThrottle> login_throttles_;
};

} // namespace platform::webui
