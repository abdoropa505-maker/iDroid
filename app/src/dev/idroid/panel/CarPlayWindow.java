// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

/**
 * The window in which the guest's Wireless iAP listener request is served.
 *
 * <p>The guest asks for that listener on its own socket, which outlives Inquiry Complete
 * (the 'J' message in BluetoothLink). Requiring the inquiry socket itself to still be open
 * refused the request for minutes between inquiries: a v0.15.1 capture shows
 * `CarPlay listener request ignored: closed=false inquiry=false carPlay=true` every 5.4 s,
 * with a listener that was up only for its 45 s window after each inquiry.
 *
 * <p>One accepted foreground inquiry opens the window for one listener window, and each
 * accepted request renews it, so a guest that keeps asking keeps the listener up. An
 * inquiry alone still cannot open it, and losing the panel or powering the guest off
 * closes it.
 */
final class CarPlayWindow {
    private long until;

    synchronized void renew(long now, long lengthMs) {
        until = now + lengthMs;
    }

    synchronized boolean open(long now) {
        return until != 0 && now < until;
    }

    synchronized void close() {
        until = 0;
    }
}
