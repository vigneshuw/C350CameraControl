# RDMA on Jetson Linux 36.x

This tutorial will guide you through the required steps to enable Baumer RDMA cameras on the [NVIDIA Jetson AGX Orin developer kit](https://developer.nvidia.com/embedded/learn/jetson-agx-orin-devkit-user-guide). 
For general information about RDMA please see the [Baumer rdma_howto](rdma_howto.md).

> **Attention**:
>
> If you use Jetson Linux 39.x or newer please follow only the common RDMA howto and skip the following steps.

This guide assumes you already have prepared a Jetson Orin with a running NVIDIA Jetson Linux OS.
To flash a Jetson Linux OS please follow the NVIDIA guidelines.

To enable RDMA we need to add the network driver to the Linux kernel and build this new kernel. In a second step, the Linux bootloader is configured to boot the new kernel.


1. As first step we need to download the sources for the current running L4T Release.
In this guideline the Jetson Linux is used in release 36.4.4. But any other version should work too.
```bash
user@host:~$ mkdir kbuild && cd kbuild
user@host:~/kbuild$ TEGRA_DL=$(sed -nE 's/^# R([0-9]*).*REVISION: ([^,]*)(.*)/r\1_release_v\2/p' /etc/nv_tegra_release)
user@host:~/kbuild$ echo $TEGRA_DL
r36_release_v4.4
user@host:~/kbuild$ wget https://developer.nvidia.com/downloads/embedded/l4t/$TEGRA_DL/sources/public_sources.tbz2
```

2. Extract the kernel sources and the required NVIDIA modules.
```bash
user@host:~/kbuild$ tar -xf public_sources.tbz2 # contain the other archives
user@host:~/kbuild$ tar -xf Linux_for_Tegra/source/kernel_src.tbz2
user@host:~/kbuild$ tar -xf Linux_for_Tegra/source/kernel_oot_modules_src.tbz2
user@host:~/kbuild$ tar -xf Linux_for_Tegra/source/nvidia_kernel_display_driver_source.tbz2
```

3. When using a common NVIDIA Jetson Linux OS all build requirements should be satisfied already.
Only the libssl developement headers need to be installed.
```bash
user@host:~/kbuild$ sudo apt install libssl-dev
```

4. Configure the Linux kernel by reading the config from the current running configuration.
```bash
user@host:~/kbuild$ zcat /proc/config.gz > kernel/kernel-jammy-src/.config
user@host:~/kbuild$ make -C kernel/kernel-jammy-src olddefconfig
```

5. Enable the required options to support the RDMA functionality. To distinguish the new Linux kernel from the current we select `rdma-tegra` as custom label .
```bash
user@host:~/kbuild$ kernel/kernel-jammy-src/scripts/config --file kernel/kernel-jammy-src/.config --set-str CONFIG_LOCALVERSION "-rdma-tegra" -e CONFIG_LOCALVERSION_AUTO -e CONFIG_CGROUP_RDMA -e CONFIG_BLK_MQ_RDMA -m CONFIG_NET_9P_RDMA -m CONFIG_NVME_RDMA -m CONFIG_NVME_TARGET_RDMA -m CONFIG_MLX4_EN -m CONFIG_MLX4_CORE -e CONFIG_MLX4_DEBUG -e CONFIG_MLX4_CORE_GEN2 -m CONFIG_MLX5_CORE -e CONFIG_MLX5_FPGA -e CONFIG_MLX5_CORE_EN -e CONFIG_MLX5_EN_ARFS -e CONFIG_MLX5_EN_RXNFC -e CONFIG_MLX5_MPFS -e CONFIG_MLX5_ESWITCH -e CONFIG_MLX5_BRIDGE -e CONFIG_MLX5_CLS_ACT -e CONFIG_MLX5_TC_SAMPLE -e CONFIG_MLX5_CORE_IPOIB -e CONFIG_MLX5_SW_STEERING -e CONFIG_MLX5_SF -m CONFIG_INFINIBAND -m CONFIG_INFINIBAND_USER_MAD -m CONFIG_INFINIBAND_USER_ACCESS -e CONFIG_INFINIBAND_USER_MEM -e CONFIG_INFINIBAND_ON_DEMAND_PAGING -e CONFIG_INFINIBAND_ADDR_TRANS -e CONFIG_INFINIBAND_ADDR_TRANS_CONFIGFS -e CONFIG_INFINIBAND_VIRT_DMA -m CONFIG_INFINIBAND_MTHCA -e CONFIG_INFINIBAND_MTHCA_DEBUG -m CONFIG_MLX4_INFINIBAND -m CONFIG_MLX5_INFINIBAND -m CONFIG_RDMA_RXE -m CONFIG_RDMA_SIW -m CONFIG_INFINIBAND_IPOIB -e CONFIG_INFINIBAND_IPOIB_CM -e CONFIG_INFINIBAND_IPOIB_DEBUG -m CONFIG_SUNRPC_XPRT_RDMA -e CONFIG_SECURITY_INFINIBAND -m CONFIG_SMC -d CONFIG_SMC_DIAG -e CONFIG_MLX5_FPGA_IPSEC -m CONFIG_INFINIBAND_EFA -m CONFIG_INFINIBAND_OCRDMA -d CONFIG_INFINIBAND_HNS -d CONFIG_INFINIBAND_IPOIB_DEBUG_DATA -m CONFIG_INFINIBAND_SRP -m CONFIG_INFINIBAND_ISER -d CONFIG_INFINIBAND_RTRS_CLIENT -d CONFIG_INFINIBAND_RTRS_SERVER -e CONFIG_CIFS_SMB_DIRECT -d CONFIG_BE2NET_HWMON -d CONFIG_BE2NET_BE2 -d CONFIG_BE2NET_BE3 -d CONFIG_BE2NET_LANCER -d CONFIG_BE2NET_SKYHAWK
```

6. Build and install the Linux RDMA kernel and the NVIDIA modules.
The argument `-j6` specify the count of parallel compiling processes. This is tested for ORIN AGX. If you run into memory issues reduce this value.
```bash
user@host:~/kbuild$ make -C kernel/kernel-jammy-src/ -j6
user@host:~/kbuild$ sudo cp kernel/kernel-jammy-src/arch/arm64/boot/Image /boot/Image.rdma
user@host:~/kbuild$ sudo make -C kernel/kernel-jammy-src modules_install
user@host:~/kbuild$ export KERNEL_HEADERS=$PWD/kernel/kernel-jammy-src
user@host:~/kbuild$ make -j6 modules
user@host:~/kbuild$ sudo -E make modules_install
```

7. Now we modify the bootloader file to load the Linux RDMA kernel by default.
This is done by copying the current boot configuration. This is named `primary` in the default case.
The copied config is modified to boot the Linux RDMA kernel.
If something bad happens and the system won't boot up anymore the `primary` configuration is still bootable by interrupting the bootloader and selecting this configuration.
```bash
user@host:~/kbuild$ CUR_CONFIG=$(sed -n 's/^DEFAULT \(.*\)/\1/p' /boot/extlinux/extlinux.conf) # get current configuration
user@host:~/kbuild$ echo $CUR_CONFIG
primary
user@host:~/kbuild$ sed -n "/^LABEL $CUR_CONFIG/,/^$/p" /boot/extlinux/extlinux.conf | sudo tee -a /boot/extlinux/extlinux.conf # backup current configuration
user@host:~/kbuild$ sudo sed -i '0,/^LABEL $CUR_CONFIG/{s//LABEL RDMA/}' /boot/extlinux/extlinux.conf # update label to RDMA
user@host:~/kbuild$ sudo sed -i '/^LABEL RDMA/,/^$/{s/MENU LABEL .*/MENU LABEL RDMA kernel/}' /boot/extlinux/extlinux.conf # update menu label to RDMA kernel
user@host:~/kbuild$ sudo sed -i '/^LABEL RDMA/,/^$/{s/LINUX .*/LINUX \/boot\/Image.rdma/}' /boot/extlinux/extlinux.conf # update Linux to boot Image.rdma
user@host:~/kbuild$ sudo sed -i 's/^DEFAULT .*/DEFAULT RDMA/' /boot/extlinux/extlinux.conf # booting RDMA kernel as default
```

8. After the reboot we check that the correct kernel was loaded.
Afterward use the tool ibv_devices to check if the RDMA card is available.
```bash
user@host:~$ uname -r # we expect a version ending on rdma-tegra
5.15.148-rdma-tegra
user@host:~$ sudo apt install ibverbs-utils
user@host:~$ ibv_devices
    device                 node GUID
    ------              ----------------
    mlx5_0              946dae0300c16e2a
```
When you see a device entry you successfully enabled the RDMA functionality for the Linux kernel.

9. When the kernel boots up successfully feel free to remove the sources and compiler outputs.
```bash
user@host:~$ rm -rf kbuild
```

# Known issues

## PCIe power supply

The [J6 PCIe connector](https://developer.nvidia.com/embedded/learn/jetson-agx-orin-devkit-user-guide/developer_kit_layout.html) has a power supply limitation of 27 watts, which may affect the stability or performance of the RDMA interface.
To get warnings about the interface use following snippet:
```bash
user@host:~$ journalctl -r | grep mlx5_pcie_event
... kernel: mlx5_core 0005:01:00.1: mlx5_pcie_event:293:(pid 130): Detected insufficient power on the PCIe slot (27W).
```
**Note:** While this warning appears during every system initialization, it seems to have no impact on RDMA functionality.
Testing with 16 concurrent 10-GigE cameras has been successful without issues.

## RDMA NICs compatibility

Currently, only Mellanox ConnectX adapters are officially supported for RDMA on Jetson Orin platform.

**Alternative options (untested):**
- [Broadcom RDMA drivers](https://techdocs.broadcom.com/us/en/storage-and-ethernet-connectivity/ethernet-nic-controllers/bcm957xxx/adapters/software-installation/installing-the-linux-driver.html#installing-the-linux-driver)
- [Intel RDMA drivers](https://www.intel.com/content/www/us/en/download/19632/linux-rdma-driver-for-the-e810-and-x722-intel-ethernet-controllers.html) 

These may provide RDMA functionality but have not been tested on this platform.
