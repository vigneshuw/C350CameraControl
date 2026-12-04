//
// Created by Vignesh Selvaraj on 11/28/26.
//

#ifndef _DEVICESESSION_H_
#define _DEVICESESSION_H_

#include <string>
#include <optional>
#include <vector>
#include <bgapi2_genicam/bgapi2_def.h>
#include <bgapi2_genicam/bgapi2_genicam.hpp>

namespace c350
{
    struct DeviceInfo
    {
        std::string model;
        std::string serial;
        std::optional<std::string> firmware;
    };

    class DeviceSession
    {
    public:
        /**
         * @brief Acquire the Baumer system list for USB3 Vision device discovery.
         */
        DeviceSession();

        /**
         * @brief Close the session and release the Baumer system list during destruction.
         */
        ~DeviceSession() noexcept;

        /**
         * @brief Disable copying because the session owns the open SDK handles.
         */
        DeviceSession(const DeviceSession&) = delete;

        /**
         * @brief Disable copy assignment to keep SDK handle ownership with one session.
         */
        DeviceSession& operator=(const DeviceSession&) = delete;

        /**
         * @brief Open a USB3 Vision camera and retain its transport handles until close().
         *
         * @param serial Camera serial number, or an empty string to open the first camera found.
         */
        void open(const std::string& serial = {});

        /**
         * @brief Close the device, interface, and system in that order. Safe to call on a closed session.
         */
        void close();

        /**
         * @brief Check whether the session holds an open device.
         *
         * @return True if a device is open.
         */
        bool isOpen() const noexcept;

        /**
         * @brief Discover USB3 Vision cameras while this session is closed.
         *
         * @return Model and serial number for each camera found. The firmware field is currently empty.
         */
        std::vector<DeviceInfo> enumerate();

        /**
         * @brief Access the camera opened by this session.
         *
         * @return Borrowed SDK device pointer, valid until the session closes.
         * @throws std::logic_error If the session has no open device.
         */
        BGAPI2::Device* getDevice();

    private:
        BGAPI2::SystemList* systems_ = nullptr;
        BGAPI2::System* system_ = nullptr;
        BGAPI2::Interface* interface_ = nullptr;
        BGAPI2::Device* device_ = nullptr;
    };

}

#endif //_DEVICESESSION_H_
