#!/bin/bash

MODE=${1:-dev}

case "$MODE" in
    dev)
        PERCENTAGE=5
        echo "[INFO] Mode: DEV selected (Target: ${PERCENTAGE}% of total RAM)"
        ;;
    prod)
        PERCENTAGE=20
        echo "[INFO] Mode: PROD selected (Target: ${PERCENTAGE}% of total RAM)"
        ;;
    light)
        PERCENTAGE=2
        echo "[INFO] Mode: LIGHT selected (Target: ${PERCENTAGE}% of total RAM)"
        ;;
    *)
        echo "[ERROR] Invalid mode: '$MODE'"
        echo "Usage: $0 {dev|prod|light}"
        exit 1
        ;;
esac

TOTAL_RAM_KB=$(awk '/MemTotal/ {print $2}' /proc/meminfo)
HUGEPAGE_SIZE_KB=$(awk '/Hugepagesize/ {print $2}' /proc/meminfo)

TARGET_RAM_KB=$(( TOTAL_RAM_KB * PERCENTAGE / 100 ))

TARGET_HUGEPAGES=$(( TARGET_RAM_KB / HUGEPAGE_SIZE_KB ))

if [ "$TARGET_HUGEPAGES" -eq 0 ]; then
    TARGET_HUGEPAGES=1
fi

TOTAL_GB=$(awk "BEGIN {printf \"%.2f\", $TOTAL_RAM_KB / 1024 / 1024}")
TARGET_MB=$(awk "BEGIN {printf \"%.2f\", $TARGET_RAM_KB / 1024}")
echo "[INFO] Total System RAM: ${TOTAL_GB} GB"
echo "[INFO] Calculated HugePages: ${TARGET_HUGEPAGES} pages (~${TARGET_MB} MB)"

CURRENT_HUGEPAGES=$(sysctl -n vm.nr_hugepages)

if [ "$CURRENT_HUGEPAGES" -lt "$TARGET_HUGEPAGES" ]; then
    echo "[INFO] Adjusting HugePages: Current ($CURRENT_HUGEPAGES) < Target ($TARGET_HUGEPAGES). Updating..."
    sudo sysctl -w vm.nr_hugepages=$TARGET_HUGEPAGES
else
    echo "[INFO] HugePages configuration is sufficient. Skipping."
fi

echo "[INFO] Building project..."
cmake -B build -DCMAKE_BUILD_TYPE=Debug 
make -C build -j$(nproc)
cp -r ./build/Anteiku ./