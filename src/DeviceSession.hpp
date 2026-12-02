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
        DeviceSession();
        ~DeviceSession() noexcept;

        DeviceSession(const DeviceSession&) = delete;
        DeviceSession& operator=(const DeviceSession&) = delete;

        void open(const std::string& serial = {});
        void close();
        bool isOpen() const noexcept;
        std::vector<DeviceInfo> enumerate();

        BGAPI2::Device* getDevice();

    private:
        BGAPI2::SystemList* systems_ = nullptr;
        BGAPI2::System* system_ = nullptr;
        BGAPI2::Interface* interface_ = nullptr;
        BGAPI2::Device* device_ = nullptr;
    };

}

#endif //_DEVICESESSION_H_
