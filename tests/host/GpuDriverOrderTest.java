// SPDX-License-Identifier: GPL-3.0-or-later
package dev.idroid.panel;

public final class GpuDriverOrderTest {
    private static void expect(boolean want, boolean stamped, String recorded, boolean socPrefers,
                               boolean floorRefused, String what) {
        boolean got = GpuDriverOrder.preferBundled(stamped, recorded, socPrefers, floorRefused);
        if (got != want)
            throw new AssertionError(what + ": stamped=" + stamped + " recorded=" + recorded
                    + " soc=" + socPrefers + " refused=" + floorRefused + " gave " + got);
    }

    private static void floor(String stamp, java.util.List<String> record, boolean want, String what) {
        boolean got = GpuDriverOrder.floorRefusedBefore(stamp, record);
        if (got != want) throw new AssertionError(what + ": stamp=" + stamp + " record=" + record
                + " gave " + got);
    }

    private static void record(String refused, String took, boolean want, String what) {
        boolean got = GpuDriverOrder.recordFloor(refused, took);
        if (got != want)
            throw new AssertionError(what + ": refused=" + refused + " took=" + took + " gave " + got);
    }

    public static void main(String[] args) {
        // No record for this stamp: the device's own driver first, as ever.
        expect(false, false, "", false, false, "a fresh stamp");
        expect(false, false, "system", false, false, "a fresh stamp after the system driver won");
        expect(false, true, "system", false, false, "the system driver that took the device");
        // The SoC the package prefers Turnip on keeps its precedence, record or not.
        expect(true, false, "", true, false, "the preferred SoC");
        expect(false, true, "system", true, false,
                "the preferred SoC with a record of the system driver");
        // The driver that last took the device goes first.
        expect(true, true, "turnip", false, false, "Turnip that took the device");
        expect(true, true, "turnip", true, false, "Turnip that took the device, preferred SoC");
        // A floor refusal costs the next boot its first attempt: the packaged driver goes first,
        // including after an update, which gives a new stamp and no record of a winner.
        expect(true, false, "", false, true, "a recorded floor refusal");
        expect(false, true, "system", false, true, "a floor refusal with the system driver's record");

        // The record only speaks for the stamp it was written under: a first install has none,
        // and an app update, a system update or another driver mode makes it stale.
        floor("1 finger auto", java.util.Arrays.asList("1 finger auto"), true, "its own stamp");
        floor("2 finger auto", java.util.Arrays.asList("1 finger auto"), false, "a new stamp");
        floor("1 finger auto", java.util.Collections.emptyList(), false, "no record at all");
        floor("1 finger auto", null, false, "no file");

        // What a probe records: the floor refused the device's own driver, and Turnip took the
        // device after it. A Turnip tried first proves nothing about the system driver.
        record("system", "turnip", true, "the system driver refused, Turnip took the device");
        record(null, "turnip", false, "Turnip took the device without a refusal before it");
        record("turnip", "turnip", false, "Turnip was tried first");
        record("system", "system", false, "the system driver took the device");
        record("system", "panvk", false, "PanVK took the device");

        System.out.println("GpuDriverOrderTest passed");
    }
}
