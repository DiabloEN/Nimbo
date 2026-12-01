#!/usr/bin/env python3
"""Summarize no-content heap addresses against vmmap malloc regions.

These snapshots are sequential, not atomic. Dirty-minus-live is an accounting
comparison, not proof that every free byte can be independently decommitted.
"""

import argparse
import bisect
import collections
import json
import re
from pathlib import Path


def byte_size(value):
    match = re.fullmatch(r"([0-9.]+)([KMG]?)", value.strip())
    if not match:
        raise ValueError(value)
    return round(float(match[1]) * {"": 1, "K": 1024, "M": 1024**2, "G": 1024**3}[match[2]])


def analyze(addresses, mapping):
    regions = []
    for line in mapping.read_text().splitlines():
        match = re.match(
            r"(MALLOC_\S+(?: \(empty\))?)\s+([0-9a-f]+)-([0-9a-f]+)\s+"
            r"\[\s*(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\].*SM=\S+\s+(\S+)",
            line,
        )
        if match:
            regions.append(
                {
                    "type": match[1],
                    "start": int(match[2], 16),
                    "end": int(match[3], 16),
                    "residentBytes": byte_size(match[5]),
                    "dirtyBytes": byte_size(match[6]),
                    "swappedBytes": byte_size(match[7]),
                    "zone": match[8],
                    "liveBytes": 0,
                    "liveObjects": 0,
                    "classes": collections.Counter(),
                }
            )
    regions.sort(key=lambda region: region["start"])
    starts = [region["start"] for region in regions]
    unmatched = collections.Counter()
    for line in addresses.read_text().splitlines():
        match = re.match(r"0x([0-9a-f]+): (.*) \((\d+) bytes\)", line)
        if not match:
            continue
        address, name, size = int(match[1], 16), match[2], int(match[3])
        index = bisect.bisect_right(starts, address) - 1
        if index < 0 or address + size > regions[index]["end"]:
            unmatched[name] += size
            continue
        region = regions[index]
        region["liveBytes"] += size
        region["liveObjects"] += 1
        region["classes"][name] += size
    totals = collections.Counter()
    for region in regions:
        region["dirtyAndSwappedMinusLiveBytes"] = (
            region["dirtyBytes"] + region["swappedBytes"] - region["liveBytes"]
        )
        region["largestClasses"] = dict(region.pop("classes").most_common(10))
        for field in ("residentBytes", "dirtyBytes", "swappedBytes", "liveBytes", "liveObjects"):
            totals[field] += region[field]
    return {
        "addresses": str(addresses),
        "mapping": str(mapping),
        "snapshotsAtomic": False,
        "contentsCaptured": False,
        "totals": dict(totals),
        "unmatchedBytes": sum(unmatched.values()),
        "largestUnmatchedClasses": dict(unmatched.most_common(10)),
        "regions": sorted(
            regions, key=lambda region: region["dirtyAndSwappedMinusLiveBytes"], reverse=True
        ),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    args = parser.parse_args()
    result = []
    for addresses in sorted(args.run.glob("heap-*-addresses.txt")):
        mapping = addresses.with_name(addresses.name.replace("-addresses.txt", "-regions.txt"))
        if mapping.exists():
            result.append(analyze(addresses, mapping))
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
