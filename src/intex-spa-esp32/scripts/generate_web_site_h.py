"""
generate_web_site_h.py
Pre-build script PlatformIO : parcourt www/ et génère include/web_site.h
Chaque fichier devient un tableau uint8_t[] avec son Content-Type et sa taille.
Une table de routage WEB_SITE_FILES[] permet au NetworkManager de servir les fichiers.

Usage automatique via platformio.ini :
  extra_scripts = pre:scripts/generate_web_site_h.py
"""

import os
import gzip
import hashlib
import mimetypes

Import("env")  # noqa: F821  (PlatformIO injecte cette fonction)

# ---------- Configuration ----------
WWW_DIR   = os.path.join(env["PROJECT_DIR"], "www")        # noqa: F821
OUT_FILE  = os.path.join(env["PROJECT_DIR"], "include", "web_site.h")  # noqa: F821
COMPRESS  = True   # Gzip les fichiers text/* à la volée
# -----------------------------------

MIME_TYPES = {
    ".html": "text/html",
    ".css":  "text/css",
    ".js":   "application/javascript",
    ".json": "application/json",
    ".png":  "image/png",
    ".jpg":  "image/jpeg",
    ".jpeg": "image/jpeg",
    ".gif":  "image/gif",
    ".svg":  "image/svg+xml",
    ".ico":  "image/x-icon",
    ".woff": "font/woff",
    ".woff2":"font/woff2",
    ".ttf":  "font/ttf",
    ".txt":  "text/plain",
    ".xml":  "text/xml",
}

def to_c_array_name(path):
    """Convertit un chemin relatif en identifiant C valide."""
    name = path.replace("/", "_").replace("\\", "_").replace(".", "_").replace("-", "_")
    return "ws_" + name.lstrip("_")

def to_url_path(rel_path):
    """Normalise le chemin relatif en URL UNIX."""
    return "/" + rel_path.replace("\\", "/")

def get_mime(filename):
    ext = os.path.splitext(filename)[1].lower()
    return MIME_TYPES.get(ext, "application/octet-stream")

def should_compress(mime):
    return COMPRESS and mime.startswith("text/") or mime in ("application/javascript", "application/json")

def file_hash(data):
    return hashlib.md5(data).hexdigest()[:8]

def generate():
    if not os.path.isdir(WWW_DIR):
        print(f"[web_site_h] WARN: dossier www/ introuvable ({WWW_DIR}), header vide généré.")
        with open(OUT_FILE, "w") as f:
            f.write("#pragma once\n// www/ vide ou absent\n#define WEB_SITE_FILE_COUNT 0\n")
        return

    entries = []  # (url, array_name, mime, compressed, data_bytes)

    for root, dirs, files in os.walk(WWW_DIR):
        dirs.sort()
        for fname in sorted(files):
            full_path = os.path.join(root, fname)
            rel_path  = os.path.relpath(full_path, WWW_DIR)
            url       = to_url_path(rel_path)
            mime      = get_mime(fname)
            array_name = to_c_array_name(rel_path)

            with open(full_path, "rb") as f:
                raw = f.read()

            compressed = False
            data = raw
            if should_compress(mime):
                gz = gzip.compress(raw, compresslevel=9)
                if len(gz) < len(raw):
                    data = gz
                    compressed = True

            entries.append((url, array_name, mime, compressed, data))
            ratio = f" ({len(data)*100//len(raw)}%)" if compressed and raw else ""
            print(f"[web_site_h] {url:40s} {mime:30s} {'gz'+ratio if compressed else 'raw':12s} {len(data):6d} bytes")

    # --- index.html → aussi accessible via / ---
    has_root = any(e[0] == "/" for e in entries)
    index_entry = next((e for e in entries if e[0] == "/index.html"), None)
    if index_entry and not has_root:
        url, array_name, mime, compressed, data = index_entry
        entries.append(("/", array_name, mime, compressed, data))

    # --- Génération du .h ---
    lines = []
    lines.append("// AUTO-GENERATED — ne pas éditer manuellement")
    lines.append("// Généré par scripts/generate_web_site_h.py depuis www/")
    lines.append("#pragma once")
    lines.append("#include <Arduino.h>")
    lines.append("")

    # Tableaux de données
    seen_arrays = set()
    for url, array_name, mime, compressed, data in entries:
        if array_name in seen_arrays:
            continue
        seen_arrays.add(array_name)
        lines.append(f"// {url}  ({mime}{'  gzip' if compressed else ''})")
        lines.append(f"static const uint8_t {array_name}[] PROGMEM = {{")
        hex_bytes = ", ".join(f"0x{b:02X}" for b in data)
        # Découpage en lignes de 16 octets
        chunk = 16
        hex_list = [f"0x{b:02X}" for b in data]
        for i in range(0, len(hex_list), chunk):
            lines.append("  " + ", ".join(hex_list[i:i+chunk]) + ",")
        lines.append("};")
        lines.append(f"static const size_t {array_name}_len = {len(data)};")
        lines.append("")

    # Structure de routage
    lines.append("struct WebSiteFile {")
    lines.append("  const char*     url;")
    lines.append("  const uint8_t*  data;")
    lines.append("  size_t          length;")
    lines.append("  const char*     contentType;")
    lines.append("  bool            gzipped;")
    lines.append("};")
    lines.append("")
    lines.append(f"#define WEB_SITE_FILE_COUNT {len(entries)}")
    lines.append("static const WebSiteFile WEB_SITE_FILES[] = {")
    for url, array_name, mime, compressed, data in entries:
        gz_str = "true" if compressed else "false"
        lines.append(f'  {{ "{url}", {array_name}, {array_name}_len, "{mime}", {gz_str} }},')
    lines.append("};")
    lines.append("")

    with open(OUT_FILE, "w") as f:
        f.write("\n".join(lines) + "\n")

    print(f"[web_site_h] ✓ {len(entries)} fichiers → include/web_site.h")

generate()
