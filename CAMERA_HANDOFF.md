# MT6768 (Redmi 12 / fire) 6.12 Camera Bringup Handoff (`cam-stage24-checkpoint`)

## What Works
- Legacy `/dev/ion` compatibility shim (`drivers/mtk-vendor/fire/fire_ion.c`) backed by DMA-BUF heaps (`mtk_mm`, `system`) + M4U/IOMMU IOVA translation (`ISP_IOC_ION_IMPORT` / `MAP_PA` / `FREE_PA`).
- `camerahalserver` initializes sensors, CSI/Seninf, and full P1/P2 pipeline without `SIGSEGV` or `allocVirtBuf` errors when `/vendor/lib64/libmtkcam_imem.so` is bind-mounted with the 4-byte `MAP_PA` bypass (`0x5468`: `e0100034` -> `87000014`).
- `ISP_IOC_SET_VIR_CQCNT` and DIP (`camera_dip.c`) handlers implemented.

## Remaining Blocker (Next Step)
- **Hard SoC/bus hang right when ISP starts streaming frames** (e.g., launching `org.codeaurora.snapcam` after pipeline config).
- Suspects to check first:
  1. `CAMSYS` / `IMGSYS` clock gate or power domain state when `camera_isp.c` touches ISP/CSI registers at stream-on (`dmesg -w` over serial/ADB before hang).
  2. SMI LARB / IOMMU port configuration or IRQ storm on ISP start.
