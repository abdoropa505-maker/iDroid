// SPDX-License-Identifier: GPL-3.0-or-later
package dev.idroid.panel;

import java.io.File;

import javax.xml.parsers.DocumentBuilderFactory;

import org.w3c.dom.Element;
import org.w3c.dom.Node;
import org.w3c.dom.NodeList;

/**
 * Home mode without a device: the decisions (LauncherHome) and the manifest that carries them.
 * The alias is the half that no test on a phone is needed for: it either answers Home with the
 * panel behind it, disabled until the setting turns it on, or Android never offers iDroid as a
 * Home app at all.
 */
public final class LauncherHomeTest {
    private static final String ANDROID = "http://schemas.android.com/apk/res/android";
    private static final String DEFAULT = "android.intent.category.DEFAULT";

    public static void main(String[] args) throws Exception {
        starts();
        setting();
        picker();
        manifest();
    }

    /** A Home start is the alias's filter: MAIN with HOME, and nothing else. */
    private static void starts() {
        if (!LauncherHome.isHomeStart(LauncherHome.ACTION_MAIN, true))
            throw new AssertionError("Home");
        if (LauncherHome.isHomeStart(LauncherHome.ACTION_MAIN, false))
            throw new AssertionError("the launcher's icon is not a Home start");
        if (LauncherHome.isHomeStart("android.intent.action.VIEW", true))
            throw new AssertionError("a view is not a Home start");
        if (LauncherHome.isHomeStart(null, true) || LauncherHome.isHomeStart(null, false))
            throw new AssertionError("no action");
    }

    /** The alias follows the setting, and is never enabled without it. */
    private static void setting() {
        if (!LauncherHome.aliasEnabled(true, true))
            throw new AssertionError("the setting on enables the alias");
        if (LauncherHome.aliasEnabled(false, true) || LauncherHome.aliasEnabled(true, false)
                || LauncherHome.aliasEnabled(false, false))
            throw new AssertionError("the alias without the setting");
    }

    /**
     * The picker is shown whenever a start withdraws the alias from a phone that was using it as
     * Home, not only when the start itself came from Home.
     */
    private static void picker() {
        if (!LauncherHome.pickerOnStart(false, true, false))
            throw new AssertionError("a Home start with the setting off");
        if (!LauncherHome.pickerOnStart(false, false, true))
            throw new AssertionError("the alias withdrawn while iDroid is Home");
        if (LauncherHome.pickerOnStart(false, false, false))
            throw new AssertionError("an ordinary start with no Home to withdraw");
        if (LauncherHome.pickerOnStart(true, true, true) || LauncherHome.pickerOnStart(true, false, true))
            throw new AssertionError("the picker while the alias stays");
    }

    /** The alias LauncherMode enables is the one the manifest declares, and only a Home app. */
    private static void manifest() throws Exception {
        Element root = document().getDocumentElement();
        String pkg = root.getAttribute("package");
        Element alias = null;
        NodeList aliases = root.getElementsByTagName("activity-alias");
        for (int i = 0; i < aliases.getLength(); i++) {
            Element candidate = (Element) aliases.item(i);
            if (LauncherHome.ALIAS.equals(qualified(pkg, attribute(candidate, "name")))) alias = candidate;
        }
        if (alias == null)
            throw new AssertionError("AndroidManifest.xml declares no " + LauncherHome.ALIAS
                    + ", which LauncherMode enables");
        if (!"dev.idroid.panel.MainActivity".equals(qualified(pkg, attribute(alias, "targetActivity"))))
            throw new AssertionError("the alias targets " + attribute(alias, "targetActivity")
                    + ", not the panel's activity");
        if (!"false".equals(attribute(alias, "enabled")))
            throw new AssertionError("the alias is enabled as installed: installing the app would"
                    + " offer a Home app without the setting");
        if (!"true".equals(attribute(alias, "exported")))
            throw new AssertionError("the alias is not exported: Android could not start it for Home");
        boolean main = false, home = false, dflt = false;
        for (Node filter = alias.getFirstChild(); filter != null; filter = filter.getNextSibling()) {
            if (!(filter instanceof Element) || !"intent-filter".equals(((Element) filter).getTagName()))
                continue;
            for (Node n = filter.getFirstChild(); n != null; n = n.getNextSibling()) {
                if (!(n instanceof Element)) continue;
                Element e = (Element) n;
                if ("action".equals(e.getTagName()) && LauncherHome.ACTION_MAIN.equals(attribute(e, "name")))
                    main = true;
                else if ("category".equals(e.getTagName())
                        && LauncherHome.CATEGORY_HOME.equals(attribute(e, "name"))) home = true;
                else if ("category".equals(e.getTagName()) && DEFAULT.equals(attribute(e, "name")))
                    dflt = true;
            }
        }
        if (!main || !home || !dflt)
            throw new AssertionError("the alias's filter is not a Home filter: MAIN " + main
                    + ", HOME " + home + ", DEFAULT " + dflt);
    }

    private static org.w3c.dom.Document document() throws Exception {
        DocumentBuilderFactory factory = DocumentBuilderFactory.newInstance();
        factory.setNamespaceAware(true);
        return factory.newDocumentBuilder().parse(manifestFile());
    }

    /** A manifest name as Android reads it: relative to the package, as .MainActivity is. */
    private static String qualified(String pkg, String name) {
        if (name.startsWith(".")) return pkg + name;
        return name.indexOf('.') < 0 ? pkg + "." + name : name;
    }

    private static String attribute(Element e, String name) {
        return e.getAttributeNS(ANDROID, name);
    }

    /** The repository's manifest, from the working directory or above it. */
    private static File manifestFile() {
        for (File dir = new File(System.getProperty("user.dir")); dir != null; dir = dir.getParentFile()) {
            File file = new File(dir, "app/AndroidManifest.xml");
            if (file.isFile()) return file;
        }
        throw new AssertionError("app/AndroidManifest.xml is not above " + System.getProperty("user.dir"));
    }
}
