# How to use RDMA functionality

# Table of contents
- [Introduction](#introduction)
- [Requirements](#requirements)
- [Hardware Setup](#hardware-setup)
- [Software Installation](#software-installation)
  - [Windows 10/11](#windows-1011)
  - [Linux](#linux)
- [Test the system](#test-the-system)

## Introduction

GigE cameras during streaming require CPU times for copy operations.
This is especially true for 10 GigE and multi-camera systems. To reduce the CPU load of
GigE Vision streams to nearly zero, Baumer offers its own RDMA capability for Windows and Linux.
This functionality offloads the copy operation from receive buffers into memory to the DMA,
which frees up the CPU for e.g. image processing tasks.

## Requirements

- Cameras with RDMA streaming functionality, power supply and cables
- supported network card, currently these are:
    1. NVIDIA Mellanox ConnectX-5
    2. NVIDIA Mellanox ConnectX-6 Dx
    3. Broadcom P150p
    4. Broadcom P210TP
- workstation or server, which supports the minimum required PCIe Generation and
  number of lanes the corresponding network card needs
- optional: network switch for multi-camera setup
- WinOF-2 Driver for NVIDIA Mellanox network cards (Windows only)
- Broadcom NetXtreme-E Driver for Broadcom network cards (Windows only)
- neoAPI 1.5, BGAPI 2.15 and/or Camera Explorer 3.5 (or higher)

## Hardware Setup

Install your network card in a PCI Express slot that meets the corresponding requirements,
like minimum PCIe Generation and number of lanes the chosen network card needs. Please see the
documentation of the respective network card for detailed information. Then connect the
cameras with the network adapter(s) directly or via a switch. To achieve the maximum speed
you need to make sure that the network card and switch support the needed bandwidth of
all cameras you want to use simultaneously.

For a system acquiring images with up to four 10GigE RDMA Cameras the following system should guarantee a flawless experience on Windows or Linux:
* Intel Core i7 8700
* 2x Broadcom P210TP on PCIe v3 with 16 Lanes
* 32 GB System Memory

Expected Systemloads:

| Setup / Cams | Bitrate | CPU Load (overall) | RAM Usage |
|       -      |    -    |          -         |     -     |
| **Windows 11 with CameraExplorer 3.5.6 (FullFrame, Mono10, Minimum Exposure, 25FPS Rendering)** | | | |
| Streaming with one VLXT-55M | 9.62 GB/s | 4 % | 5.5 GB |
| Streaming with two VLXT-55M | 2 x 9.62 GB/s | 7 % | 5.9 GB |
| Streaming with four VLXT-55M | 4 x 9.62 GB/s | 17 % | 6.3 GB |
| **Windows 11 with CameraExplorer 3.5.6 (FullFrame, Mono10, Minimum Exposure, no Rendering)** | | | |
| Streaming with four VLXT-55M | 4 x 9.62 GB/s | 3 % | 6.2 GB |
| **Debian Linux 13 with CameraExplorer 3.5.6 (FullFrame, Mono10, Minimum Exposure, 25FPS Rendering)** | | | |
| Streaming with one VLXT-55M | 9.62 GB/s | 6 % | 3.5 GB |
| Streaming with two VLXT-55M | 2 x 9.62 GB/s | 8 % | 3.8 GB |
| Streaming with four VLXT-55M | 4 x 9.62 GB/s | 15 % | 4.4 GB |
| **Debian Linux 13 with CE 3.5.6 (FullFrame, Mono10, Minimum Exposure, no Rendering)** | | | |
| Streaming with four VLXT-55M | 4 x 9.62 GB/s | 9 % | 4.4 GB |
| **Orin AGX (30W) Jetson Linux 39.2 with CameraExplorer 3.5.6 (FullFrame, Mono10, Minimum Exposure, 25FPS Rendering)** | | | |
| Streaming with one VLXT-55M | 9.62 GB/s | 17 % | 2.7 GB |
| **Orin AGX (30W) Jetson Linux 39.2 with CE 3.5.6 (FullFrame, Mono10, Minimum Exposure, no Rendering)** | | | |
| Streaming with one VLXT-55M | 9.62 GB/s | 7 % | 2.7 GB |

## Software Installation

### Windows 10/11

To utilize RDMA streams you need to install the corresponding driver for the used network card.
You need to install the WinOF-2 driver for NVIDIA Mellanox cards, which can be downloaded from [here](https://network.nvidia.com/products/adapter-software/ethernet/windows/winof-2/).
And for Broadcom cards you need to install the NetXtreme-E driver, which can be downloaded from [here](https://www.broadcom.com/products/ethernet-connectivity/network-adapters).
After successful installation everything should be up and running.

**Note:** For improved performance set the Device Driver Option "Jumbo Packets" to 9014 Bytes.
In case of a Broadcom device also set "Network Direct MTU" to 4096 Bytes.
```powershell
# following commands need an admin powershell
$ Set-NetAdapterAdvancedProperty -Name "<your_connection>" -RegistryKeyword "*JumboPacket" -RegistryValue 9014
# additional setting for broadcom devices
$ Set-NetAdapterAdvancedProperty -Name "<your_connection>" -RegistryKeyword "*NetworkDirectRoCEFrameSize" -RegistryValue 4096
```

### Linux

The RDMA functionality has been tested with the following Linux distributions:
- Ubuntu 22.04 / 24.04 / 26.04
- Fedora 44
- AlmaLinux 9.4
- DGX OS 7
- Jetson Linux 36.x / 39.x

Other distributions and other versions may work too.

To use the RDMA functionality with Linux you need to install one additional dependency
with the package manager of your Linux distribution:

- Ubuntu 24.04 / DGX OS 7 / Jetson Linux 39.x: `sudo apt install librdmacm1t64`
- Ubuntu 22.04 / Jetson Linux 36.x: `sudo apt install librdmacm1`
- Fedora 44 / AlmaLinux 9.4: `sudo dnf install librdmacm`

The Linux kernel includes built-in drivers for the most supported RDMA network cards.
But when using Broadcom NICs with the chipset BCM574XX we recommend to install the latest Broadcom driver from the [website](https://www.broadcom.com/products/ethernet-connectivity/network-adapters) for better stability.

**Note**: When using Jetson Linux 36.x see following [instructions](./rdma_howto_jetson.md).

**Attention**: It is required that `max locked memory` is set to unlimited. You can check this with the `prlimit` command.
```bash
$ prlimit -l
RESOURCE DESCRIPTION                              SOFT       HARD UNITS
MEMLOCK  max locked-in-memory address space 4023631872 4023631872 bytes # values should be unlimited, we need to increase it
$ # temporary increase the limit for the current shell session
$ sudo prlimit --pid=$$ -l=unlimited
$ # persistent system wide increase
$ sudo bash -c "echo \* hard memlock unlimited > /etc/security/limits.d/99-rdma-limits.conf"
$ sudo bash -c "echo \* soft memlock unlimited >> /etc/security/limits.d/99-rdma-limits.conf"
```

Also it is recommended to increase the MTU size to 9014.
```bash
$ sudo nmcli connection modify <your_connection> 802-3-ethernet.mtu 9014
$ sudo nmcli connection up <your_connection> # apply changes
```

## Test the system

The easiest way to test your setup is by using the Camera Explorer.
Launch the Camera Explorer and open a camera with RDMA capability. If the system is
configured correctly, the Baumer software should use the RDMA functionality automatically.
To confirm this please check the "Data Stream" widget. The feature "StreamDriverModel" should show "RDMA".

You can also use the BGAPI example 001_ImageCaptureMode_Polling. When executing this example with
a RDMA camera connected, the "StreamDriverModel" shown at 5.1.9., should display "RDMA".
In the example Source Code you can also see how to access this information by yourself.
