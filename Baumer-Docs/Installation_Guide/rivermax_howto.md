# HowTo use Rivermax with BGAPI

## Introductuion

To achieve a stable image aquisition from GigE Vision based cameras it is important to watch the CPU utilisation carefully. This is especially true for 10 GigE and multi-camera systems. To reduce CPU load of GigE Vision streams Baumer offers its own Filterdriver for Windows which bypasses some of the Windows Ethernet Socket stack. 

To further reduce CPU load, offloading some of the protocol work is required. Baumer supports the NVIDIA ConnectX-5 and ConnectX-6 smart nics with NVIDIA Rivermax to achieve that offload. With this technology up to 16 10-GigE Streams (160 GBit) have been tested and confirmed to work on a single CPU.

## Attention

Building high performance systems requires a lot of know-how about the underlying system and components. Each component can limit the maximum throughput of your system dramatically. Especially, you need to understand your CPU and chiplet architecture, how PCIe lanes and memory is configured and connected.
From our experience it is easier to work with single CPU systems as multi-CPU systems add complexity to memory handling.


## Requirements

    - Cameras with powersupply and cables
    - Suitable workstation or server
    - Suitable switch (optional)
    - NVIDIA ConnectX5 or 6 network card(s)
    - NVIDIA Drivers
    - NVIDIA Rivermax SDK 1.21 (API Version 15.1.14.10)
    - neoAPI 1.4, BGAPI 2.13 and/or Camera Explorer 3.4 (or higher)

## Hardware Setup

Install your ConnectX-5 or ConnectX-6 network adapter in a PCI Express slot that meets the corresponding requirements (PCI generation and number of lanes). Than connect the cameras with the network adapter(s) directly or via a swich. If you are using a switch, make sure it is configured according to your needs.

## Software Installation

The Baumer Software is linked to a specific Rivermax version, please ensure that your system meets our requirements.

We tested Rivermax on Microsoft Windows 10 Enterprise 64Bit (1809), Windows Server 2019 64Bit (Version 1809) and Ubuntu 20.04 for other suitable options please refer to the NVIDIA Rivermax documentation.

Please follow the NVIDIA Rivermax Installation guide to install the network card drivers and the Rivermax SDK. To install BGAPI follow the Baumer installation guide.

Rivermax requires a valid license to run, if you bought NVIDIA Network Cards from Baumer they will come bundled with a Licence file. If you bought them seperately you can buy licences from NVIDIA direcly. Please make sure that you copy the file into the subfolder of the NVIDIA Rivermax SDK where the rivermax binary file is located (e.g C:/Program Files/Mellanox/Rivermax/lib under Windows and /opt/mellanox/rivermax under Linux) and rename it to rivermax.lic. For detailed information, please follow the NVIDIA Rivermax License Generation Procedure.

After installing all required software please adjust the following configuration settings:

    - Set the IP Adress of your Networkcard
    - Enable jumbo frames (9014 Byte)
    - Set Receive Descriptors to 4096
    - Set prefered Numa Node on multi CPU machines to prefer the closest Numa

## Test the system

The easiest way to test your setup is by using the Camera Explorer.

- Open the Camera Explorer
- Open one of the Cameras
- Check the "Data Stream" Widget.

If the system is configured correctly, the Baumer software should use NVIDIA Rivermax automatically. To confirm this please check the "Data Stream" widget. The feature "StreamDriverModel" should show "Rivermax".

You can also check the setup using the Baumer GAPI. The following system features for the Baumer GigE Vision producer can help:
    - DriverSelector -> index to the list of available drivers
    - DriverName -> Name of the currently selected drivers
    - DriverVersion -> Version of the currently selected driver
    - DriverAPIVersionMatch -> Flag, indicating if the found driver version is supported by BGAPI


## Further reading

https://developer.nvidia.com/networking/rivermax-getting-started (Account required)
https://enterprise-support.nvidia.com/s/article/rivermax-linux-performance-tuning-guide--1-x
https://enterprise-support.nvidia.com/s/article/Rivermax-Windows-Performance-Tuning-Guide


