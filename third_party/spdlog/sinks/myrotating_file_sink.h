//
// Copyright(c) 2015 Gabi Melman.
// Distributed under the MIT License (http://opensource.org/licenses/MIT)
//

#pragma once

#ifndef SPDLOG_H
#include "spdlog/spdlog.h"
#endif

#include "spdlog/details/file_helper.h"
#include "spdlog/details/null_mutex.h"
#include "spdlog/fmt/fmt.h"
#include "spdlog/sinks/base_sink.h"

#include <cerrno>
#include <chrono>
#include <ctime>
#include <mutex>
#include <string>
#include <tuple>

namespace spdlog {
namespace sinks {

//
// Rotating file sink based on size
//
template <typename Mutex>
class myrotating_file_sink final : public base_sink<Mutex> {
public:
    myrotating_file_sink(filename_t base_filename, std::size_t max_size, std::size_t max_files, bool rotate_on_open = false)
        : base_filename_(std::move(base_filename)), max_size_(max_size), max_files_(max_files), lastIndex(1) {
        priv_filename_ = calc_filename(base_filename_, 0);
        file_helper_.open(priv_filename_);
        current_size_ = file_helper_.size();  // expensive. called only once
        if (rotate_on_open && current_size_ > 0) {
            rotate_();
        }
    }

    // calc filename according to index and file extension if exists.
    // e.g. calc_filename("logs/mylog.txt, 3) => "logs/mylog.3.txt".
    static filename_t calc_filename(const filename_t& filename, std::size_t index) {
        typename std::conditional<std::is_same<filename_t::value_type, char>::value, fmt::memory_buffer,
                                  fmt::wmemory_buffer>::type w;
        auto now = log_clock::now();
        auto tm = now_tm(now);
        filename_t basename, ext;
        std::tie(basename, ext) = details::file_helper::split_by_extension(filename);
        if (index != 0u) {
            fmt::format_to(w, SPDLOG_FILENAME_T("{}{:04d}-{:02d}-{:02d} {:02d}{:02d}{:02d}.{}{}"), basename, tm.tm_year + 1900, tm.tm_mon + 1,
                           tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, index, ext);
        } else {
            fmt::format_to(w, SPDLOG_FILENAME_T("{}{:04d}-{:02d}-{:02d}{}"), basename, 
                           tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, ext);
        }
        return fmt::to_string(w);
    }

    const filename_t& filename() const { return file_helper_.filename(); }

protected:
    void sink_it_(const details::log_msg& msg) override {
        fmt::memory_buffer formatted;
        sink::formatter_->format(msg, formatted);
        current_size_ += formatted.size();
        if (current_size_ > max_size_) {
            rotate_();
            current_size_ = formatted.size();
        }
        file_helper_.write(formatted);
    }

    void flush_() override { file_helper_.flush(); }

private:
    // Rotate files:
    // log.txt -> log.1.txt
    // log.1.txt -> log.2.txt
    // log.2.txt -> log.3.txt
    // log.3.txt -> delete
    void rotate_() {
        using details::os::filename_to_str;
        //filename_t currentFileName = calc_filename(base_filename_, 0);
        file_helper_.close();
        
        filename_t current_filename = calc_filename(base_filename_, 0);
        bool date_changed = priv_filename_ != current_filename;
        if (date_changed) {
            lastIndex = 1;
        }
        for (; lastIndex < max_files_; lastIndex++) {
            filename_t target = calc_filename(base_filename_, lastIndex);
            if (details::file_helper::file_exists(target)) {
                continue;
            }

            //if (!rename_file(currentFileName, target)) {
            if (!rename_file(priv_filename_, target)) {
                // if failed try again after a small delay.
                // this is a workaround to a windows issue, where very high rotation
                // rates can cause the rename to fail with permission denied (because of antivirus?).
                details::os::sleep_for_millis(100);
                //if (!rename_file(currentFileName, target)) {
                if (!rename_file(priv_filename_, target)) {
                    file_helper_.reopen(true);  // truncate the log file anyway to prevent it to grow beyond its limit!
                    current_size_ = 0;
                    //throw spdlog_ex("myrotating_file_sink: failed renaming " + filename_to_str(currentFileName) + " to "
                    throw spdlog_ex("myrotating_file_sink: failed renaming " + filename_to_str(priv_filename_) + " to "
                                        + filename_to_str(target),
                                    errno);
                }
            } else {
                if (date_changed) {
                    priv_filename_ = current_filename;
                }
            }
            lastIndex++;
            break;
        }
        // file_helper_.close();
        // for (auto i = max_files_; i > 0; --i) {
        //     filename_t src = calc_filename(base_filename_, i - 1);
        //     if (!details::file_helper::file_exists(src)) {
        //         continue;
        //     }
        //     filename_t target = calc_filename(base_filename_, i);
        //    if (!rename_file(src, target)) {
        //        // if failed try again after a small delay.
        //        // this is a workaround to a windows issue, where very high rotation
        //        // rates can cause the rename to fail with permission denied (because of antivirus?).
        //        details::os::sleep_for_millis(100);
        //        if (!rename_file(src, target)) {
        //            file_helper_.reopen(true);  // truncate the log file anyway to prevent it to grow beyond its limit!
        //            current_size_ = 0;
        //            throw spdlog_ex("myrotating_file_sink: failed renaming " + filename_to_str(src) + " to "
        //                                + filename_to_str(target),
        //                            errno);
        //        }
        //    }
        //}
        //file_helper_.reopen(true);
        file_helper_.open(priv_filename_, true);
    }

    // delete the target if exists, and rename the src file  to target
    // return true on success, false otherwise.
    bool rename_file(const filename_t& src_filename, const filename_t& target_filename) {
        // try to delete the target file in case it already exists.
        (void)details::os::remove(target_filename);
        return details::os::rename(src_filename, target_filename) == 0;
    }

    static tm now_tm(log_clock::time_point tp) {
        time_t tnow = log_clock::to_time_t(tp);
        return spdlog::details::os::localtime(tnow);
    }

    filename_t base_filename_;
    std::size_t max_size_;
    std::size_t max_files_;
    std::size_t current_size_;
    details::file_helper file_helper_;
    // 20230728
    std::size_t lastIndex;
    filename_t priv_filename_;
};

using myrotating_file_sink_mt = myrotating_file_sink<std::mutex>;
using myrotating_file_sink_st = myrotating_file_sink<details::null_mutex>;

}  // namespace sinks

//
// factory functions
//

// template <typename Factory = default_factory>
// inline std::shared_ptr<logger> myrotating_logger_mt(const std::string& logger_name, const filename_t& filename,
//                                                     size_t max_file_size, size_t max_files, bool rotate_on_open = false) {
//     return Factory::template create<sinks::myrotating_file_sink_mt>(logger_name, filename, max_file_size, max_files,
//                                                                     rotate_on_open);
// }
//
// template <typename Factory = default_factory>
// inline std::shared_ptr<logger> myrotating_logger_st(const std::string& logger_name, const filename_t& filename,
//                                                     size_t max_file_size, size_t max_files, bool rotate_on_open = false) {
//     return Factory::template create<sinks::myrotating_file_sink_st>(logger_name, filename, max_file_size, max_files,
//                                                                     rotate_on_open);
// }
}  // namespace spdlog
