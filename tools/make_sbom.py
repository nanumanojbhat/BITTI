#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""Software bill of materials (SPDX 2.3 JSON) for a release: make_sbom.py <version> <file>... > sbom.spdx.json"""
import hashlib, json, os, re, sys, time
ver, files = sys.argv[1], sys.argv[2:]; rt = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "build_rtc.sh")).read()
ldc = re.search(r"^LDC=(\w+)", rt, re.M).group(1); mb = re.search(r"mbedtls-(3\.6\.\d+)", rt).group(1); OWN = "MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0"
def pkg(i, n, v, lic, url, sums=None): return {"SPDXID": "SPDXRef-" + i, "name": n, "versionInfo": v, "licenseConcluded": "NOASSERTION", "licenseDeclared": lic, "copyrightText": "NOASSERTION", "downloadLocation": url, "filesAnalyzed": False, **({"checksums": sums} if sums else {})}
top = [pkg("file%d" % k, os.path.basename(f), ver, OWN, "https://github.com/nanumanojbhat/BITTI/releases/download/v%s/%s" % (ver, os.path.basename(f)), [{"algorithm": "SHA256", "checksumValue": hashlib.sha256(open(f, "rb").read()).hexdigest()}]) for k, f in enumerate(files)]
sub = "included with libdatachannel " + ldc[:12]
dep = [pkg("mbedtls", "Mbed TLS", mb, "Apache-2.0 OR GPL-2.0-or-later", "https://github.com/Mbed-TLS/mbedtls"), pkg("libdatachannel", "libdatachannel", ldc, "MPL-2.0", "git+https://github.com/paullouisageneau/libdatachannel@" + ldc),
       pkg("libjuice", "libjuice", sub, "MPL-2.0", "https://github.com/paullouisageneau/libjuice"), pkg("usrsctp", "usrsctp", sub, "BSD-3-Clause", "https://github.com/sctplab/usrsctp"), pkg("plog", "plog", sub, "MIT", "https://github.com/SergiusTheBest/plog"), pkg("json", "JSON for Modern C++", sub, "MIT", "https://github.com/nlohmann/json")]
print(json.dumps({"spdxVersion": "SPDX-2.3", "dataLicense": "CC0-1.0", "SPDXID": "SPDXRef-DOCUMENT", "name": "BITTI " + ver, "documentNamespace": "https://github.com/nanumanojbhat/BITTI/sbom/%s/%s" % (ver, top[0]["checksums"][0]["checksumValue"][:16]),
  "creationInfo": {"created": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()), "creators": ["Person: Manoj Bhat", "Tool: make_sbom.py"]}, "packages": top + dep,
  "relationships": [{"spdxElementId": "SPDXRef-DOCUMENT", "relationshipType": "DESCRIBES", "relatedSpdxElement": t["SPDXID"]} for t in top] + [{"spdxElementId": t["SPDXID"], "relationshipType": "CONTAINS", "relatedSpdxElement": d["SPDXID"]} for t in top for d in dep]}, indent=1))
