"""Convert verified local copies of Vector's resources to preview.bin."""
import argparse
import hashlib
import math
import struct
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path

from preview_sources import DIGESTS, LAYERS


def checked_assets(directory):
    assets = {}
    for name, digest in DIGESTS.items():
        path = directory / name
        if path.stat().st_size > 128 * 1024:
            raise ValueError(f"Resource is too large: {name}")
        content = path.read_bytes()
        if hashlib.sha256(content).hexdigest() != digest:
            raise ValueError(f"Unexpected Vector asset: {name}")
        assets[name] = content
    return assets


def integer(data, number):
    data.extend(struct.pack("<I", number))


def decimal(data, *numbers):
    if any(not math.isfinite(number) or abs(number) > 100000 for number in numbers):
        raise ValueError("Invalid geometry number")
    data.extend(struct.pack("<" + "f" * len(numbers), *numbers))


def string(data, text):
    encoded = text.encode("ascii")
    if not 0 < len(encoded) < 96:
        raise ValueError("Invalid geometry identifier")
    data.append(len(encoded))
    data.extend(encoded)


def number(element, attr, default="0"):
    return float(element.get(attr, default))


def write_nodes(data, nodes):
    integer(data, len(nodes))
    for node in nodes:
        string(data, node.tag)
        decimal(data, *(number(node, axis) for axis in "XYZ"),
                number(node, "Mass", "1"), number(node, "Attenuation"))
        dynamic = node.get("Cloth") == "1" and node.get("Fixed") != "1"
        anchor = node.get("Type") == "Node" and not node.tag.startswith(("Detector", "Camera"))
        macros = int(node.attrib["NodesCount"]) if node.get("Type") == "MacroNode" else 0
        data.extend((dynamic, anchor, macros))
        for index in range(1, macros + 1):
            string(data, node.attrib[f"ChildNode{index}"])
            decimal(data, number(node, f"LCC{index}"))


def write_edges(data, edges):
    integer(data, len(edges))
    for edge in edges:
        for name in (edge.tag, edge.attrib["End1"], edge.attrib["End2"]):
            string(data, name)
        decimal(data, number(edge, "Length"))


def write_figures(data, figures):
    selected = [figure for kind in ("Capsule", "Triangle")
                for figure in figures if figure.get("Type") == kind]
    integer(data, len(selected))
    for figure in selected:
        capsule = figure.get("Type") == "Capsule"
        data.append(capsule)
        if capsule:
            string(data, figure.attrib["Edge"])
            decimal(data, *(number(figure, attr) for attr in ("Margin1", "Margin2", "Radius1")))
        else:
            for index in range(1, 4):
                string(data, figure.attrib[f"Node{index}"])


def write_frames(data, run, bone_count):
    frames, = struct.unpack_from("<I", run)
    record = 5 + 12 * bone_count
    if frames < 17 or len(run) != 4 + frames * record:
        raise ValueError("Unexpected size of run.bin")
    for index in range(16):
        start = 4 + index * record
        bones, = struct.unpack_from("<I", run, start + 1)
        if bones != bone_count:
            raise ValueError("Run animation does not match skeleton")
        data.extend(run[start + 5:start + record])


def convert(assets):
    data = bytearray(b"VAP1")
    for name in LAYERS:
        root = ET.fromstring(assets[name])
        string(data, name)
        write_nodes(data, root.findall("Nodes/*"))
        write_edges(data, [edge for edge in root.findall("Edges/*")
                           if edge.get("End1") and edge.get("End2")])
        write_figures(data, root.findall("Figures/*"))
    skeleton = ET.fromstring(assets["0.xml"])
    write_frames(data, assets["run.bin"], len(skeleton.findall("Nodes/*")))
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("assets", type=Path, help="Directory with the original wardrobe XML and run.bin")
    parser.add_argument("--output", type=Path, default=Path("resources/preview.bin"))
    args = parser.parse_args()
    data = convert(checked_assets(args.assets))
    parent = args.output.parent
    parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=parent, delete=False) as output:
        temporary = Path(output.name)
        try:
            output.write(data)
            output.close()
            temporary.replace(args.output)
        finally:
            temporary.unlink(missing_ok=True)
    print(args.output)


if __name__ == "__main__":
    main()