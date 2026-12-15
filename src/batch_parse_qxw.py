import xml.etree.ElementTree as ET
import json
import os
import sys
import glob
import platform

# Fallback-Farbtabelle, falls ein Farbrad in der .qxf nur Farbnamen ohne Hex-Wert hat
COLOR_NAME_MAP = {
    "white": "#FFFFFF", "open": "#FFFFFF", "red": "#FF0000", "green": "#00FF00",
    "blue": "#0000FF", "yellow": "#FFFF00", "cyan": "#00FFFF", "magenta": "#FF00FF",
    "orange": "#FF8000", "amber": "#FFBF00", "uv": "#5500FF", "pink": "#FF69B4",
    "lime": "#BFFF00", "cto": "#FFD2A1", "ctb": "#A1D2FF"
}

def get_qxf_search_paths():
    paths = [os.getcwd()]
    sys_os = platform.system()
    if sys_os == "Windows":
        paths += [r"C:\QLC+\Fixtures", os.path.expandvars(r"%USERPROFILE%\QLC+\Fixtures")]
    elif sys_os == "Darwin":
        paths += ["/Applications/QLC+.app/Contents/Resources/Fixtures", os.path.expanduser("~/Library/Application Support/QLC+/Fixtures")]
    else:
        paths += ["/usr/share/qlcplus/fixtures", os.path.expanduser("~/.qlcplus/fixtures")]
    return [p for p in paths if os.path.exists(p)]

def hex_to_rgb(hex_str):
    hex_str = hex_str.lstrip("#")
    if len(hex_str) == 6:
        return [int(hex_str[i:i+2], 16) for i in (0, 2, 4)]
    return [255, 255, 255]

def parse_qxf_details(manufacturer, model, mode_name, num_channels):
    roles = ["GENERIC"] * num_channels
    ch_names = [f"Ch{i+1}" for i in range(num_channels)]
    color_wheel = []
    gobo_wheel = []
    strobe_min = 0

    for base_dir in get_qxf_search_paths():
        for root, _, files in os.walk(base_dir):
            for f in files:
                if f.endswith(".qxf"):
                    try:
                        tree = ET.parse(os.path.join(root, f))
                        r = tree.getroot()
                        ns = {"q": r.tag.split("}")[0].strip("{")} if "}" in r.tag else {}
                        p = "q:" if ns else ""
                        m_el = r.find(f"{p}Manufacturer", ns)
                        mod_el = r.find(f"{p}Model", ns)
                        if m_el is not None and mod_el is not None and m_el.text == manufacturer and mod_el.text == model:
                            all_channels = {}
                            for ch in r.findall(f"{p}Channel", ns):
                                c_name = ch.attrib.get("Name", "")
                                grp = ch.find(f"{p}Group", ns)
                                grp_txt = grp.text.upper() if grp is not None and grp.text else "GENERIC"
                                byte_order = grp.attrib.get("Byte", "0") if grp is not None else "0"
                                col = ch.attrib.get("Preset", "")
                                role = grp_txt

                                if "Red" in col or "red" in c_name.lower(): role = "RED"
                                elif "Green" in col or "green" in c_name.lower(): role = "GREEN"
                                elif "Blue" in col or "blue" in c_name.lower(): role = "BLUE"
                                elif "White" in col or "white" in c_name.lower(): role = "WHITE"
                                elif "Dimmer" in col or "dimmer" in c_name.lower() or grp_txt == "INTENSITY":
                                    role = "DIMMER"
                                elif "Pan" in col or "pan" in c_name.lower():
                                    role = "PAN_FINE" if (byte_order == "1" or "fine" in c_name.lower()) else "PAN"
                                elif "Tilt" in col or "tilt" in c_name.lower():
                                    role = "TILT_FINE" if (byte_order == "1" or "fine" in c_name.lower()) else "TILT"
                                elif "Strobe" in col or "Shutter" in col or "strobe" in c_name.lower() or "shutter" in c_name.lower() or grp_txt == "SHUTTER":
                                    role = "STROBE"
                                elif grp_txt == "COLOUR":
                                    role = "COLOR_WHEEL"
                                elif grp_txt == "GOBO":
                                    role = "GOBO"

                                # Capabilities (Farbrad-Segmente, Gobos, Strobe-Bereich) auslesen
                                caps = []
                                for cap in ch.findall(f"{p}Capability", ns):
                                    c_min = int(cap.attrib.get("Min", 0))
                                    c_max = int(cap.attrib.get("Max", 255))
                                    c_txt = (cap.text or "").strip()
                                    res1 = cap.attrib.get("Res1", "")
                                    caps.append((c_min, c_max, c_txt, res1))

                                all_channels[c_name] = (role, caps)

                            for mode in r.findall(f"{p}Mode", ns):
                                if mode.attrib.get("Name") == mode_name:
                                    for m_ch in mode.findall(f"{p}Channel", ns):
                                        idx = int(m_ch.attrib.get("Number", 0))
                                        cname = m_ch.text
                                        if idx < num_channels and cname in all_channels:
                                            role, caps = all_channels[cname]
                                            roles[idx] = role
                                            ch_names[idx] = cname[:10]

                                            if role == "COLOR_WHEEL" and not color_wheel:
                                                for c_min, c_max, c_txt, res1 in caps:
                                                    rgb = [255, 255, 255]
                                                    if res1.startswith("#"):
                                                        rgb = hex_to_rgb(res1)
                                                    else:
                                                        for k, v in COLOR_NAME_MAP.items():
                                                            if k in c_txt.lower():
                                                                rgb = hex_to_rgb(v)
                                                                break
                                                    color_wheel.append({"min": c_min, "max": c_max, "rgb": rgb, "name": c_txt[:10]})

                                            elif role == "GOBO" and not gobo_wheel:
                                                for c_min, c_max, c_txt, _ in caps:
                                                    gobo_wheel.append({"min": c_min, "max": c_max, "name": c_txt[:10]})

                                            elif role == "STROBE" and strobe_min == 0:
                                                for c_min, c_max, c_txt, _ in caps:
                                                    if "strobe" in c_txt.lower() or "flash" in c_txt.lower():
                                                        strobe_min = c_min
                                                        break
                                                if strobe_min == 0:
                                                    strobe_min = 16 # Sinnvoller Standardwert
                                    return roles, ch_names, color_wheel, gobo_wheel, strobe_min
                    except Exception:
                        continue
    return roles, ch_names, color_wheel, gobo_wheel, strobe_min

def parse_single_qxw(qxw_path, out_json_path):
    tree = ET.parse(qxw_path)
    root = tree.getroot()
    ns = {"q": root.tag.split("}")[0].strip("{")} if "}" in root.tag else {}
    p = "q:" if ns else ""

    engine = root.find(f"{p}Engine", ns)
    vc = root.find(f"{p}VirtualConsole", ns)

    fixtures_map = {}
    for fx in engine.findall(f"{p}Fixture", ns):
        fx_id = int(fx.find(f"{p}ID", ns).text)
        name = fx.find(f"{p}Name", ns).text
        manuf = fx.find(f"{p}Manufacturer", ns).text
        model = fx.find(f"{p}Model", ns).text
        mode = fx.find(f"{p}Mode", ns).text
        universe = int(fx.find(f"{p}Universe", ns).text)
        address = int(fx.find(f"{p}Address", ns).text)
        channels = int(fx.find(f"{p}Channels", ns).text)

        roles, ch_names, c_wheel, g_wheel, strobe_min = parse_qxf_details(manuf, model, mode, channels)
        def idx_of(role_name):
            return roles.index(role_name) if role_name in roles else -1

        fixtures_map[fx_id] = {
            "id": fx_id,
            "name": name[:16],
            "universe": universe,
            "startAddr": address,
            "channels": channels,
            "chNames": ch_names,
            "isMovingHead": ("PAN" in roles or "TILT" in roles),
            "chPan": idx_of("PAN"),
            "chPanFine": idx_of("PAN_FINE"),
            "chTilt": idx_of("TILT"),
            "chTiltFine": idx_of("TILT_FINE"),
            "chDimmer": idx_of("DIMMER"),
            "chRed": idx_of("RED"),
            "chGreen": idx_of("GREEN"),
            "chBlue": idx_of("BLUE"),
            "chWhite": idx_of("WHITE"),
            "chStrobe": idx_of("STROBE"),
            "strobeMin": strobe_min,
            "chColorWheel": idx_of("COLOR_WHEEL"),
            "colorWheel": c_wheel,
            "chGobo": idx_of("GOBO"),
            "goboWheel": g_wheel,
            "inVC": False
        }

    if vc is not None:
        for elem in vc.iter():
            for fx_ref in elem.findall(f".//{p}Fixture", ns):
                fid = int(fx_ref.attrib.get("ID", -1))
                if fid in fixtures_map:
                    fixtures_map[fid]["inVC"] = True
            for ch_ref in elem.findall(f".//{p}Channel", ns):
                fid = int(ch_ref.attrib.get("Fixture", -1))
                if fid in fixtures_map:
                    fixtures_map[fid]["inVC"] = True

    show_title = os.path.splitext(os.path.basename(qxw_path))[0]
    output_data = {
        "project": show_title,
        "fixtures": list(fixtures_map.values())
    }

    with open(out_json_path, "w", encoding="utf-8") as f:
        json.dump(output_data, f, indent=2, ensure_ascii=False)
print(f"  [OK] {show_title}.json ({len(fixtures_map)} Fixtures)")
def main():
if len(sys.argv) < 2:
print("Verwendung: python batch_parse_qxw.py <ordner_oder_qxw_dateien...>")
sys.exit(1)
qxw_files = []
for arg in sys.argv[1:]:
if os.path.isdir(arg):
qxw_files.extend(glob.glob(os.path.join(arg, "*.qxw")))
elif os.path.isfile(arg) and arg.endswith(".qxw"):
qxw_files.append(arg)
if not qxw_files:
print("Keine .qxw-Dateien gefunden.")
sys.exit(1)
export_root = "sd_export"
shows_dir = os.path.join(export_root, "qlc_shows")
os.makedirs(shows_dir, exist_ok=True)
wifi_file = os.path.join(export_root, "wifi.json")
if not os.path.exists(wifi_file):
with open(wifi_file, "w", encoding="utf-8") as wf:
json.dump({
"ssid": "DEIN_WLAN_NAME",
"pass": "DEIN_WLAN_PASSWORT",
"ap_ssid": "Cardputer-DMX",
"ap_pass": "12345678",
"remote_universe": 3
}, wf, indent=2)
print(f"Erstellt: {wifi_file}")
print(f"Konvertiere {len(qxw_files)} QLC+ Projekte nach '{shows_dir}':")
for qxw in qxw_files:
base_name = os.path.splitext(os.path.basename(qxw))[0]
parse_single_qxw(qxw, os.path.join(shows_dir, f"{base_name}.json"))
print("\nFertig! Kopiere den Inhalt von 'sd_export/' direkt auf deine microSD-Karte.")
if name == "main":
main()