//
// Created by aam-edge on 11/28/26.
//

#include "DeviceSession.hpp"
#include <iostream>
#include <utility>
#include <stdexcept>

namespace
{
    std::runtime_error makeSdkError(BGAPI2::Exceptions::IException& error)
    {
        return std::runtime_error(
        std::string("BGAPI2 ") + error.GetFunctionName().get() +
        ": " + error.GetErrorDescription().get());
    }
}


c350::DeviceSession::DeviceSession(): systems_(BGAPI2::SystemList::GetInstance()){}


c350::DeviceSession::~DeviceSession()
{
    // The close method will attempt a clean-up of all handles
    try
    {
        close();
    } catch (...) {}

    // Keep SDK exceptions from escaping the destructor
    try
    {
        BGAPI2::SystemList::ReleaseInstance();
    } catch (...) {}

}


bool c350::DeviceSession::isOpen() const noexcept
{
    return device_ != nullptr;
}


void c350::DeviceSession::open(const std::string& serial)
{
    if (isOpen()) {throw std::logic_error("Camera is already open");}

    try
    {
        systems_->Refresh();
        for (auto s = systems_->begin(); s != systems_->end(); s++)
        {
            auto* candidateSystem = *s;
            // Allow only USB3 Vision transport type
            if (std::string(candidateSystem->GetTLType().get()) != "U3V") continue;
            candidateSystem->Open();
            system_ = candidateSystem;
            // Interface within a transport provider can have multiple cameras that are USB3 Vision
            BGAPI2::InterfaceList* ifaces = system_->GetInterfaces();
            ifaces->Refresh(100);
            for (auto i = ifaces->begin(); i != ifaces->end(); i++)
            {
                auto *candidateInterface = *i;
                candidateInterface->Open();
                interface_ = candidateInterface;
                // If a single USB3 has a hub of multiple cameras - open first one
                BGAPI2::DeviceList* devs = interface_->GetDevices();
                devs->Refresh(100);
                for (auto d = devs->begin(); d != devs->end(); ++d)
                {
                    auto* candidate = *d;
                    if (serial.empty() || serial == candidate->GetSerialNumber().get())
                    {
                        candidate->Open();
                        device_ = candidate;
                        return;
                    }
                }

                // If no cameras were to be found
                interface_ = nullptr;
                candidateInterface->Close();
            }
            system_ = nullptr;
            candidateSystem->Close();
        }
        throw std::runtime_error("No matching USB3 Vision camera found");
    } catch (...)
    {
        try
        {
            close();
        } catch (...)
        {

        }

        // Handle exceptions from BGAPI2 separately
        try
        {
            throw;
        } catch (BGAPI2::Exceptions::IException& error)
        {
            throw makeSdkError(error);
        }

    }
}


BGAPI2::Device* c350::DeviceSession::getDevice()
{
    if (isOpen())
    {
        return device_;
    }
    throw std::logic_error("Camera is not open/found");
}


void c350::DeviceSession::close()
{
    std::exception_ptr firstError;

    // Lambda for error handling
    auto closeHandle = [&firstError](auto*& handle)
    {
        auto* opened = std::exchange(handle, nullptr);
        if (opened == nullptr)
        {
            return;
        }

        try
        {
            opened->Close();
        } catch (...)
        {
            if (!firstError)
            {
                firstError = std::current_exception();
            }
        }
    };

    closeHandle(device_);
    closeHandle(interface_);
    closeHandle(system_);

    if (firstError)
    {
        try
        {
            std::rethrow_exception(firstError);
        } catch (BGAPI2::Exceptions::IException& error)
        {
            throw makeSdkError(error);
        }

    }

}


std::vector<c350::DeviceInfo> c350::DeviceSession::enumerate()
{
    // Vectors of devices
    std::vector<c350::DeviceInfo> devices;

    if (isOpen()) {throw std::logic_error("Camera is already open");}

    try
    {
        systems_->Refresh();
        for (auto s = systems_->begin(); s != systems_->end(); s++)
        {
            auto* candidateSystem = *s;
            // Allow only USB3 Vision transport type
            if (std::string(candidateSystem->GetTLType().get()) != "U3V") continue;
            candidateSystem->Open();
            system_ = candidateSystem;
            // Interface within a transport provider can have multiple cameras that are USB3 Vision
            BGAPI2::InterfaceList* ifaces = system_->GetInterfaces();
            ifaces->Refresh(100);
            for (auto i = ifaces->begin(); i != ifaces->end(); i++)
            {
                auto *candidateInterface = *i;
                candidateInterface->Open();
                interface_ = candidateInterface;
                // If a single USB3 has a hub of multiple cameras - open first one
                BGAPI2::DeviceList* devs = interface_->GetDevices();
                devs->Refresh(100);
                for (auto d = devs->begin(); d != devs->end(); ++d)
                {
                    auto* candidate = *d;

                    // Get all the devices into a vector
                    devices.push_back(c350::DeviceInfo{
                        candidate->GetModel().get(),
                        candidate->GetSerialNumber().get(),
                std::nullopt
                    });
                }

                // Close the interface
                interface_ = nullptr;
                candidateInterface->Close();
            }
            system_ = nullptr;
            candidateSystem->Close();
        }

        return devices;
    } catch (...)
    {
        try
        {
            close();
        } catch (...)
        {

        }

        // Handle exceptions from BGAPI2 separately
        try
        {
            throw;
        } catch (BGAPI2::Exceptions::IException& error)
        {
            throw makeSdkError(error);
        }
    }
}

