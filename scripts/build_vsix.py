#!/usr/bin/env python3
"""
Builds a standard VS Code .vsix package (Open Packaging Conventions ZIP)
from editors/vscode-justscript/ with zero external npm/vsce dependencies.
"""

import json
import os
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXT_DIR = os.path.join(ROOT, "editors", "vscode-justscript")
BUILD_DIR = os.path.join(ROOT, "build")

CONTENT_TYPES_XML = """<?xml version="1.0" encoding="utf-8"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
  <Default Extension=".json" ContentType="application/json"/>
  <Default Extension=".js" ContentType="application/javascript"/>
  <Default Extension=".md" ContentType="text/markdown"/>
  <Default Extension=".vsixmanifest" ContentType="text/xml"/>
</Types>
"""


def build_manifest(pkg: dict) -> str:
    name = pkg["name"]
    version = pkg["version"]
    publisher = pkg.get("publisher", "justscript")
    display = pkg.get("displayName", name)
    desc = pkg.get("description", "")
    engine = pkg.get("engines", {}).get("vscode", "^1.75.0")
    return f"""<?xml version="1.0" encoding="utf-8"?>
<PackageManifest Version="2.0.0" xmlns="http://schemas.microsoft.com/developer/vsx-schema/2011" xmlns:d="http://schemas.microsoft.com/developer/vsx-schema-design/2011">
  <Metadata>
    <Identity Language="en-US" Id="{name}" Version="{version}" Publisher="{publisher}"/>
    <DisplayName>{display}</DisplayName>
    <Description xml:space="preserve">{desc}</Description>
    <Tags>justscript,scripting,lsp</Tags>
    <Categories>Programming Languages,Linters</Categories>
    <GalleryFlags>Public</GalleryFlags>
    <Properties>
      <Property Id="Microsoft.VisualStudio.Code.Engine" Value="{engine}"/>
      <Property Id="Microsoft.VisualStudio.Code.ExtensionDependencies" Value=""/>
      <Property Id="Microsoft.VisualStudio.Code.ExtensionPack" Value=""/>
      <Property Id="Microsoft.VisualStudio.Code.ExtensionKind" Value="workspace"/>
    </Properties>
  </Metadata>
  <Installation>
    <InstallationTarget Id="Microsoft.VisualStudio.Code"/>
  </Installation>
  <Dependencies/>
  <Assets>
    <Asset Type="Microsoft.VisualStudio.Code.Manifest" Path="extension/package.json" Addressable="true"/>
    <Asset Type="Microsoft.VisualStudio.Services.Content.Details" Path="extension/README.md" Addressable="true"/>
  </Assets>
</PackageManifest>
"""


def main() -> int:
    pkg_path = os.path.join(EXT_DIR, "package.json")
    with open(pkg_path, "r", encoding="utf-8") as f:
        pkg = json.load(f)

    os.makedirs(BUILD_DIR, exist_ok=True)
    out_name = f"{pkg['name']}-{pkg['version']}.vsix"
    out_path = os.path.join(BUILD_DIR, out_name)

    with zipfile.ZipFile(out_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("[Content_Types].xml", CONTENT_TYPES_XML)
        zf.writestr("extension.vsixmanifest", build_manifest(pkg))

        for dirpath, _, filenames in os.walk(EXT_DIR):
            for fname in sorted(filenames):
                full_path = os.path.join(dirpath, fname)
                rel_path = os.path.relpath(full_path, EXT_DIR).replace("\\", "/")
                arc_path = f"extension/{rel_path}"
                zf.write(full_path, arc_path)

    size_kb = os.path.getsize(out_path) / 1024.0
    print(f"[ok] Built VSIX: {out_path} ({size_kb:.1f} KiB)")
    print(f"     Install in VS Code: code --install-extension {out_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
