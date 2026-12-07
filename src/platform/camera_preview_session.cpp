/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "camera_preview_session.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>
#include <utility>

#if !USE_DESKTOP
#include <fcntl.h>
#include <libcamera/base/shared_fd.h>
#include <libcamera/base/unique_fd.h>
#include <libcamera/camera.h>
#include <libcamera/camera_manager.h>
#include <libcamera/framebuffer.h>
#include <libcamera/framebuffer_allocator.h>
#include <libcamera/formats.h>
#include <libcamera/orientation.h>
#include <libcamera/property_ids.h>
#include <libcamera/request.h>
#include <libcamera/stream.h>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace platform::camera {
namespace {

constexpr int kPreviewWidth  = 320;
constexpr int kPreviewHeight = 170;
constexpr auto kSimFrameDelay = std::chrono::milliseconds(33);

std::string to_lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

#if !USE_DESKTOP
bool configure_rpi_apps_pipeline(std::string& error) {
    const char* existing = std::getenv("LIBCAMERA_RPI_CONFIG_FILE");
    if (existing && existing[0]) {
        return true;
    }

    constexpr const char* config_paths[] = {
        "/usr/local/share/libcamera/pipeline/rpi/vc4/rpi_apps.yaml",
        "/usr/share/libcamera/pipeline/rpi/vc4/rpi_apps.yaml",
    };

    for (const char* path : config_paths) {
        struct stat info {};
        if (::stat(path, &info) == 0 && S_ISREG(info.st_mode)) {
            if (::setenv("LIBCAMERA_RPI_CONFIG_FILE", path, 1) == 0) {
                return true;
            }
            error = std::string("Failed to set LIBCAMERA_RPI_CONFIG_FILE: ") + std::strerror(errno);
            return false;
        }
    }

    error = "Raspberry Pi rpi_apps.yaml pipeline configuration was not found";
    return false;
}

struct MappedBuffer {
    void* addr{nullptr};
    size_t length{0};
    size_t data_offset{0};
    size_t data_size{0};
    int fd{-1};
};

#endif

uint16_t rgb888_to_rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return static_cast<uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

} // namespace

struct PreviewSession::Impl {
    mutable std::mutex mutex;
    std::vector<uint16_t> latest_frame;
    int width{kPreviewWidth};
    int height{kPreviewHeight};
    uint64_t sequence{0};
    std::atomic_bool running{false};
    bool have_frame{false};
    std::string last_error;

#if !USE_DESKTOP
    std::unique_ptr<libcamera::CameraManager> manager;
    std::shared_ptr<libcamera::Camera> camera;
    std::unique_ptr<libcamera::CameraConfiguration> config;
    std::unique_ptr<libcamera::FrameBufferAllocator> allocator;
    libcamera::Stream* preview_stream{nullptr};
    std::vector<std::unique_ptr<libcamera::Request>> requests;
    std::map<const libcamera::FrameBuffer*, MappedBuffer> mapped_buffers;
    std::vector<libcamera::Stream*> streams;
#endif

#if USE_DESKTOP
    std::atomic_bool stop_requested{false};
    std::thread worker;
#endif

    Impl() {
        latest_frame.assign(static_cast<size_t>(kPreviewWidth) * static_cast<size_t>(kPreviewHeight), 0);
    }

    ~Impl() { stop(); }

    bool start(std::string& error) {
        error.clear();
        stop();

#if USE_DESKTOP
        stop_requested.store(false);
        running.store(true);
        worker = std::thread([this] { simulate_preview_loop(); });
        return true;
#else
        if (!configure_rpi_apps_pipeline(error)) {
            return false;
        }

        manager = std::make_unique<libcamera::CameraManager>();
        if (manager->start()) {
            error = "CameraManager start failed";
            manager.reset();
            return false;
        }

        std::shared_ptr<libcamera::Camera> selected;
        for (const auto& cam : manager->cameras()) {
            std::string model_text = cam->id();
            if (auto model = cam->properties().get(libcamera::properties::Model)) {
                model_text = *model;
            }
            const std::string lowered = to_lower(model_text);
            if (!selected || lowered.find("imx219") != std::string::npos) {
                selected = cam;
                if (lowered.find("imx219") != std::string::npos) {
                    break;
                }
            }
        }

        if (!selected) {
            error = "No libcamera camera found";
            stop();
            return false;
        }

        camera = selected;
        if (camera->acquire()) {
            error = "Camera acquire failed";
            stop();
            return false;
        }

        config = camera->generateConfiguration({libcamera::StreamRole::Viewfinder});
        if (!config || config->size() != 1) {
            error = "Camera preview configuration generation failed";
            stop();
            return false;
        }

        config->orientation                         = libcamera::Orientation::Rotate180;
        libcamera::StreamConfiguration& preview_cfg = config->at(0);
        preview_cfg.size.width                      = kPreviewWidth;
        preview_cfg.size.height                     = kPreviewHeight;
        preview_cfg.pixelFormat                     = libcamera::formats::RGB565;
        preview_cfg.bufferCount                     = 3;

        if (config->validate() == libcamera::CameraConfiguration::Invalid) {
            error = "Invalid camera preview configuration";
            stop();
            return false;
        }

        if (camera->configure(config.get())) {
            error = "Camera preview configure failed";
            stop();
            return false;
        }

        libcamera::StreamConfiguration& active = config->at(0);
        if (active.pixelFormat != libcamera::formats::RGB565) {
            error = "Camera preview did not configure RGB565 output";
            stop();
            return false;
        }
        preview_stream = active.stream();
        width          = static_cast<int>(active.size.width);
        height         = static_cast<int>(active.size.height);

        allocator = std::make_unique<libcamera::FrameBufferAllocator>(camera);
        if (allocator->allocate(preview_stream) < 0) {
            error = "Camera preview buffer allocation failed";
            stop();
            return false;
        }

        const auto& buffers = allocator->buffers(preview_stream);
        if (buffers.empty()) {
            error = "Camera preview buffers are missing";
            stop();
            return false;
        }

        mapped_buffers.clear();
        requests.clear();
        for (const auto& buffer : buffers) {
            const auto& planes = buffer->planes();
            if (planes.empty()) {
                error = "Camera preview buffer has no planes";
                stop();
                return false;
            }

            MappedBuffer mapped;
            for (const auto& plane : planes) {
                const long page_size_value = ::sysconf(_SC_PAGE_SIZE);
                const size_t page_size = page_size_value > 0 ? static_cast<size_t>(page_size_value) : 4096u;
                const size_t plane_offset = static_cast<size_t>(plane.offset);
                const size_t map_offset   = plane_offset & ~(page_size - 1u);
                const size_t data_offset  = plane_offset - map_offset;
                const size_t map_length   = data_offset + static_cast<size_t>(plane.length);

                void* memory = ::mmap(nullptr,
                                      map_length,
                                      PROT_READ | PROT_WRITE,
                                      MAP_SHARED,
                                      plane.fd.get(),
                                      map_offset);
                if (memory == MAP_FAILED) {
                    error = std::string("Camera preview mmap failed: ") + std::strerror(errno);
                    stop();
                    return false;
                }

                mapped.addr       = memory;
                mapped.length     = map_length;
                mapped.data_offset = data_offset;
                mapped.data_size   = static_cast<size_t>(plane.length);
                mapped.fd          = plane.fd.get();
            }
            mapped_buffers[buffer.get()] = mapped;

            auto request = camera->createRequest();
            if (!request || request->addBuffer(preview_stream, buffer.get()) < 0) {
                error = "Camera preview request creation failed";
                stop();
                return false;
            }
            requests.push_back(std::move(request));
        }

        camera->requestCompleted.connect(this, &Impl::request_complete);
        if (camera->start()) {
            error = "Camera start failed";
            stop();
            return false;
        }

        for (auto& request : requests) {
            if (camera->queueRequest(request.get()) < 0) {
                error = "Camera initial request queue failed";
                stop();
                return false;
            }
        }

        running.store(true);
        return true;
#endif
    }

    void stop() {
#if USE_DESKTOP
        stop_requested.store(true);
        if (worker.joinable()) {
            worker.join();
        }
        running.store(false);
        have_frame = false;
        return;
#else
        running.store(false);
        if (camera) {
            camera->requestCompleted.disconnect(this);
            (void)camera->stop();
        }

        requests.clear();

        for (auto& item : mapped_buffers) {
            if (item.second.addr && item.second.addr != MAP_FAILED) {
                ::munmap(item.second.addr, item.second.length);
            }
        }
        mapped_buffers.clear();
        allocator.reset();
        config.reset();
        if (camera) {
            camera->release();
            camera.reset();
        }
        if (manager) {
            manager->stop();
            manager.reset();
        }
        preview_stream = nullptr;
        have_frame = false;
#endif
    }

    bool copy_frame_rgb565(std::vector<uint16_t>& frame, int& out_width, int& out_height) const {
        std::scoped_lock lock(mutex);
        if (!running.load() || !have_frame || latest_frame.empty()) {
            return false;
        }
        frame      = latest_frame;
        out_width  = width;
        out_height = height;
        return true;
    }

private:
#if USE_DESKTOP
    void simulate_preview_loop() {
        std::vector<uint16_t> frame(static_cast<size_t>(kPreviewWidth) * static_cast<size_t>(kPreviewHeight), 0);
        uint64_t tick = 0;
        while (!stop_requested.load()) {
            for (int y = 0; y < kPreviewHeight; ++y) {
                for (int x = 0; x < kPreviewWidth; ++x) {
                    const uint8_t r = static_cast<uint8_t>((x * 255) / std::max(1, kPreviewWidth - 1));
                    const uint8_t g = static_cast<uint8_t>((y * 255) / std::max(1, kPreviewHeight - 1));
                    const uint8_t b = static_cast<uint8_t>((tick * 5 + x + y) & 0xFF);
                    frame[static_cast<size_t>(y) * static_cast<size_t>(kPreviewWidth) + static_cast<size_t>(x)] =
                        rgb888_to_rgb565(r, g, b);
                }
            }
            {
                std::scoped_lock lock(mutex);
                latest_frame = frame;
                width        = kPreviewWidth;
                height       = kPreviewHeight;
                have_frame   = true;
                ++sequence;
            }
            ++tick;
            std::this_thread::sleep_for(kSimFrameDelay);
        }
    }
#else
    void request_complete(libcamera::Request* request) {
        if (!request || request->status() == libcamera::Request::RequestCancelled) {
            return;
        }

        if (!running || !camera || !preview_stream) {
            return;
        }

        libcamera::FrameBuffer* buffer = request->findBuffer(preview_stream);
        if (!buffer) {
            return;
        }

        const auto map_it = mapped_buffers.find(buffer);
        if (map_it == mapped_buffers.end()) {
            return;
        }

        const auto& mapped = map_it->second;
        const size_t pixel_count = static_cast<size_t>(width) * static_cast<size_t>(height);
        std::vector<uint16_t> next_frame(pixel_count, 0);
        const size_t copy_bytes = std::min(mapped.data_size, pixel_count * sizeof(uint16_t));
        const auto* src = static_cast<const uint8_t*>(mapped.addr) + mapped.data_offset;
        std::memcpy(next_frame.data(), src, copy_bytes);

        {
            std::scoped_lock lock(mutex);
            latest_frame = std::move(next_frame);
            have_frame   = true;
            ++sequence;
        }

        request->reuse();
        if (request->addBuffer(preview_stream, buffer) < 0) {
            last_error = "Failed to re-add preview buffer";
            return;
        }
        if (camera->queueRequest(request) < 0) {
            last_error = "Failed to requeue preview request";
        }
    }
#endif
};

PreviewSession::PreviewSession()
    : impl_(std::make_unique<Impl>()) {
}

PreviewSession::~PreviewSession() = default;

bool PreviewSession::start(std::string& error) {
    return impl_ ? impl_->start(error) : false;
}

void PreviewSession::stop() {
    if (impl_) {
        impl_->stop();
    }
}

bool PreviewSession::running() const {
    return impl_ && impl_->running.load();
}

bool PreviewSession::copy_frame_rgb565(std::vector<uint16_t>& frame, int& width, int& height) const {
    return impl_ ? impl_->copy_frame_rgb565(frame, width, height) : false;
}

} // namespace platform::camera
