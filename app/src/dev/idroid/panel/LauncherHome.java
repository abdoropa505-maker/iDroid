// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

/**
 * Home (launcher) mode's decisions, apart from Android so that they can be read and tested
 * without a device: the alias the manifest declares, what a start intent is, whether the alias
 * belongs enabled, and when Android's own home-app picker has to be shown. {@link LauncherMode}
 * does the Android side: the alias, the setting and the picker.
 */
final class LauncherHome {
    /**
     * The manifest's HOME activity-alias, the component Android starts for Home. It targets the
     * panel's activity and is declared disabled: installing the app never offers a Home app on
     * its own. LauncherHomeTest reads AndroidManifest.xml and holds the two together.
     */
    static final String ALIAS = "dev.idroid.panel.HomeActivity";
    /** Android's action and category for "this is the home screen", on that alias. */
    static final String ACTION_MAIN = "android.intent.action.MAIN";
    static final String CATEGORY_HOME = "android.intent.category.HOME";

    private LauncherHome() {
    }

    /**
     * Whether a start is Android asking for its home screen rather than the launcher's icon:
     * the alias's own filter, so a share or an install never counts as one.
     */
    static boolean isHomeStart(String action, boolean hasHomeCategory) {
        return ACTION_MAIN.equals(action) && hasHomeCategory;
    }

    /** Whether the alias belongs enabled: the setting, and never on its own. */
    static boolean aliasEnabled(boolean wanted, boolean applies) {
        return wanted && applies;
    }

    /**
     * Whether a start has to show Android's home-app picker. The alias is withdrawn when the
     * setting is off, when the guest is no longer the phone, and when the app is opened without
     * it; if iDroid was the Home app, the phone is left without one until the user picks, so the
     * picker is shown whichever of those took the alias away, not only a Home start.
     */
    static boolean pickerOnStart(boolean enabled, boolean homeStart, boolean wasHome) {
        return !enabled && (homeStart || wasHome);
    }
}
