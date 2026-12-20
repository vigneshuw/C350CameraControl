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

    /**
     * @brief Own the BGAPI2 transport and device handles for one camera.
     *
     * @note Use from one thread. Device pointers borrowed from this session
     * are valid only while the session owns the open device.
     */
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
         * @throws std::logic_error If a device is already open.
         * @throws std::runtime_error If no matching device opens or the SDK reports an error.
         */
        void open(const std::string& serial = {});

        /**
         * @brief Close the device, interface, and system in that order. Safe to call on a closed session.
         * @throws std::runtime_error If the SDK reports a close failure.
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
         * @throws std::logic_error If a device is already open.
         * @throws std::runtime_error If the SDK reports a discovery error.
         */
        std::vector<DeviceInfo> enumerate();

        /**
         * @brief Access the camera opened by this session.
         *
         * @return Borrowed SDK device pointer, valid until the session closes. The caller leaves closing and deletion to the session.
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
