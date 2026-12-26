// SPDX-License-Identifier: GPL-3.0-or-later
package dev.idroid.panel;

/** Which driver is tried first, from what the last boot recorded and what its log says. */
final class GpuDriverOrder {
    private GpuDriverOrder() {}

    /** The record's name for Turnip, the driver a phone's package carries. */
    static final String TURNIP = "turnip";

    /**
     * Whether the driver the package carries goes before the device's own.
     *
     * <p>The device's own driver goes first on a first boot, and again after a change that gives
     * a new stamp (an app update, a system update or another driver mode), so that a working
     * system driver is not passed over. Two things put the packaged driver ahead of it: the SoC
     * the package prefers Turnip on, and the driver that last took the device. The third is a
     * driver the runtime's floor refused on the previous boot: it cannot take this device, and
     * the boot after a new stamp would spend its first attempt on the same refusal, which is the
     * one attempt a phone without a working system driver cannot spare.
     */
    static boolean preferBundled(boolean stamped, String recorded, boolean socPrefers,
                                 boolean floorRefused) {
        if (socPrefers && !stamped) return true;
        if (stamped && TURNIP.equals(recorded)) return true;
        // A refusal is about the device and its driver, not about the stamp: it still holds
        // after an update, which is when the order would otherwise go back to the system driver.
        return floorRefused && !stamped;
    }
}
