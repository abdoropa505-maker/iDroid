// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

/**
 * The window the panel keeps for a foreground CarPlay inquiry, replayed at the request
 * cadence of the v0.15.1 capture on #5920: the guest asks every 5.4 s and the listener
 * used to lapse between inquiries.
 */
public final class CarPlayWindowTest {
    private static final long WINDOW_MS = 45_000;  // BluetoothDiscovery.BondWindow.VISIBLE_SECONDS
    private static final long ASK_MS = 5_400;      // the guest's cadence in the capture

    private static void check(boolean ok) {
        if (!ok) throw new AssertionError();
    }

    public static void main(String[] args) {
        CarPlayWindow window = new CarPlayWindow();
        check(!window.open(0));  // no inquiry yet: the listener request is refused

        window.renew(1_000, WINDOW_MS);
        check(window.open(1_000));
        check(window.open(1_000 + WINDOW_MS - 1));
        check(!window.open(1_000 + WINDOW_MS));  // lapses without a request

        // Ten minutes of the capture's cadence: each accepted request renews the window,
        // so the listener never closes between inquiries.
        window.close();
        window.renew(10_000, WINDOW_MS);
        long now = 10_000;
        for (int i = 0; i < 111; ++i) {
            now += ASK_MS;
            check(window.open(now));
            window.renew(now, WINDOW_MS);
        }
        check(window.open(now + WINDOW_MS - 1));
        check(!window.open(now + WINDOW_MS));

        // Losing the panel closes it, and a request after that cannot reopen it.
        window.close();
        check(!window.open(now + 1));

        // A later accepted inquiry opens a fresh window.
        window.renew(now + 2, WINDOW_MS);
        check(window.open(now + 2));
    }
}
