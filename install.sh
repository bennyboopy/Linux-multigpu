#!/usr/bin/env bash
set -euo pipefail
sudo apt update
sudo apt install -y build-essential cmake ninja-build python3 pciutils vulkan-tools mesa-vulkan-drivers libvulkan-dev
