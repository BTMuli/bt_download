"""Emit licenses, SPDX and a bundle-path checksum manifest for a static helper."""

import argparse
import hashlib
import json
import uuid
from datetime import datetime, timezone
from pathlib import Path


def is_build_metadata_only(installed: Path, name: str, triplet: str):
    inventories = list((installed / "vcpkg/info").glob(f"{name}_*_{triplet}.list"))
    if len(inventories) != 1:
        return False
    files = [line for line in inventories[0].read_text().splitlines()
             if line and not line.endswith("/")]
    metadata = {f"{triplet}/share/{name}/vcpkg.spdx.json",
                f"{triplet}/share/{name}/vcpkg_abi_info.txt"}
    return bool(files) and all(
        file in metadata or (file.startswith(f"{triplet}/share/") and file.endswith(".cmake"))
        for file in files
    )


def generate(runtime: Path, installed: Path, triplet: str, version: str):
    helper = runtime / "bt_download"
    if not helper.is_file():
        raise ValueError(f"Missing installed helper: {helper}")
    records = {}
    for paragraph in (installed / "vcpkg/status").read_text().split("\n\n"):
        record = {}
        for line in paragraph.splitlines():
            if ": " in line and not line.startswith(" "):
                key, value = line.split(": ", 1)
                record[key] = value
        if (record.get("Architecture") == triplet and "Feature" not in record
                and record.get("Status") == "install ok installed"):
            records[record["Package"]] = record
    required = {"curl", "libtorrent", "nlohmann-json", "openssl", "zlib"}
    if not required <= records.keys():
        raise ValueError(f"Missing vcpkg packages: {sorted(required - records.keys())}")
    licenses = runtime / "licenses"
    licenses.mkdir(exist_ok=True)
    packages = [{
        "name": "bt_download", "SPDXID": "SPDXRef-Package-bt-download",
        "versionInfo": version, "downloadLocation": "NOASSERTION",
        "filesAnalyzed": False, "licenseConcluded": "NOASSERTION",
        "licenseDeclared": "NOASSERTION", "copyrightText": "NOASSERTION",
    }]
    relationships = [{
        "spdxElementId": "SPDXRef-DOCUMENT", "relationshipType": "DESCRIBES",
        "relatedSpdxElement": "SPDXRef-Package-bt-download",
    }]
    notices = ["bt_download third-party notices\nInstalled vcpkg build dependencies\n"]
    for name, record in sorted(records.items()):
        copyright_file = installed / triplet / "share" / name / "copyright"
        build_only = False
        if copyright_file.is_file():
            text = copyright_file.read_text()
            (licenses / f"{name}.txt").write_text(text)
        else:
            # vcpkg's boost-uninstall is an empty management port that installs
            # only a CMake wrapper and package metadata, without a copyright.
            # Check the actual inventory rather than ignoring missing licenses.
            build_only = is_build_metadata_only(installed, name, triplet)
            if not build_only:
                raise FileNotFoundError(f"Missing dependency copyright: {copyright_file}")
            text = "Build-only package: installs CMake files and package metadata, no runtime code.\n"
        notices.append(f"\n{'-' * 72}\n{name}\n{'-' * 72}\n{text}")
        package_version = record["Version"]
        if record.get("Port-Version", "0") != "0":
            package_version += "#" + record["Port-Version"]
        packages.append({
            "name": name, "SPDXID": "SPDXRef-Package-" + name,
            "versionInfo": package_version, "downloadLocation": "NOASSERTION",
            "filesAnalyzed": False, "licenseConcluded": "NOASSERTION",
            "licenseDeclared": "NOASSERTION", "copyrightText": "NOASSERTION",
        })
        if build_only:
            packages[-1]["comment"] = text.strip()
        if name in {"curl", "libtorrent", "nlohmann-json"}:
            relationships.append({
                "spdxElementId": "SPDXRef-Package-bt-download",
                "relationshipType": "DEPENDS_ON",
                "relatedSpdxElement": "SPDXRef-Package-" + name,
            })
        for dependency in record.get("Depends", "").split(", "):
            dependency = dependency.split(" ")[0].split(":")[0]
            if dependency in records:
                relationships.append({
                    "spdxElementId": "SPDXRef-Package-" + name,
                    "relationshipType": "DEPENDS_ON",
                    "relatedSpdxElement": "SPDXRef-Package-" + dependency,
                })
    (runtime / "THIRD_PARTY_NOTICES.txt").write_text("".join(notices))
    sbom = {
        "spdxVersion": "SPDX-2.3", "dataLicense": "CC0-1.0",
        "SPDXID": "SPDXRef-DOCUMENT", "name": f"bt_download-{version}-{triplet}",
        "documentNamespace": f"https://bangumi.today/spdx/macos/{version}-{uuid.uuid4()}",
        "creationInfo": {
            "created": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
            "creators": ["Tool: bt_download macOS metadata generator"],
        },
        "packages": packages, "relationships": relationships,
    }
    (runtime / "sbom.spdx.json").write_text(json.dumps(sbom, indent=2) + "\n")
    files = []
    for file in sorted(runtime.rglob("*")):
        if file.is_symlink():
            raise ValueError(f"Unexpected symlink in static runtime: {file}")
        if not file.is_file() or file.name == "runtime-manifest.json":
            continue
        source = file.relative_to(runtime).as_posix()
        if source != "bt_download" and not (
            source.startswith("licenses/") or source in {
                "THIRD_PARTY_NOTICES.txt", "sbom.spdx.json"
            }
        ):
            raise ValueError(f"Unexpected file in static runtime: {source}")
        files.append({
            "source": source,
            "bundlePath": ("Helpers/bt_download" if source == "bt_download"
                           else "Resources/bt_download/" + source),
            "sha256": hashlib.sha256(file.read_bytes()).hexdigest(),
        })
    manifest = {"schemaVersion": 1, "architecture": "arm64",
                "minimumSystemVersion": "15.0", "files": files}
    (runtime / "runtime-manifest.json").write_text(
        json.dumps(manifest, indent=2) + "\n"
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--runtime", required=True, type=Path)
    parser.add_argument("--installed", required=True, type=Path)
    parser.add_argument("--triplet", required=True)
    parser.add_argument("--version", required=True)
    args = parser.parse_args()
    generate(args.runtime, args.installed, args.triplet, args.version)
