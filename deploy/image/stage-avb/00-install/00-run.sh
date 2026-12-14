#!/bin/bash -e
# pi-gen host-side hook: copy only the explicitly prepared source and public disks.
install -d "${ROOTFS_DIR}/opt/avb-build" "${ROOTFS_DIR}/usr/share/avbanger/image"
tar -xf files/source.tar -C "${ROOTFS_DIR}/opt/avb-build"
cp -a files/runtime/. "${ROOTFS_DIR}/usr/share/avbanger/image/"
cp files/build-root.sh "${ROOTFS_DIR}/opt/avb-build/build-root.sh"
install -m644 files/RELEASE_VERSION.md "${ROOTFS_DIR}/usr/share/avbanger/RELEASE_VERSION.md"
cp files/source-revision "${ROOTFS_DIR}/opt/avb-build/SOURCE_REVISION"
install -d "${ROOTFS_DIR}/usr/share/avbanger/disks"
cp files/disks/*.DSK "${ROOTFS_DIR}/usr/share/avbanger/disks/"
