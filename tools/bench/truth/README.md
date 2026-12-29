# SATE6 trace data

The JSON files contain only IDs, CWE taxonomy IDs and file/line locations from
SARD `manifest.sarif` code-flow locations and CWE taxonomy, supplemented by the suite pages’ CWE labels. The suite membership comes from
[NIST suite 118](https://samate.nist.gov/SARD/test-suites/118) and
[suite 119](https://samate.nist.gov/SARD/test-suites/119); individual manifests
are in each linked test-case version download. The SQLite file contains 30
buggy cases. The Wireshark files contain 75 buggy and 75 fixed dependency
cases respectively. NIST marks the fixed cases deprecated and still labels
them `bad`; treating these locations as clean is a benchmark assumption, not
an assertion in the manifests. See `docs/impl/bench/sate6.md` for limitations.
