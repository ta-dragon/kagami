import os
import tempfile
import unittest

import suites

TASK = """input_files: '%s'
properties:
  - property_file: ../properties/valid-memsafety.prp
    expected_verdict: %s
%s  - property_file: ../properties/no-overflow.prp
    expected_verdict: true
  - property_file: ../properties/unreach-call.prp
    expected_verdict: true
options:
  data_model: ILP32
"""


def write(root, path, text):
    path = os.path.join(root, path)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


def task(root, rel, source, bad=False):
    stem = os.path.basename(rel)
    write(root, rel + ".i", source)
    sub = "    subproperty: valid-deref\n" if bad else ""
    write(root, rel + ".yml", TASK % (stem + ".i", "false" if bad else "true", sub))


class SvcompReaderTest(unittest.TestCase):
    def test_sets_groups_and_judged_cwes(self):
        with tempfile.TemporaryDirectory() as root:
            task(root, "c/a/one", "int main(void) { return 1; }\n", bad=True)
            task(root, "c/a/two", "int main(void) { return 2; }\n")
            task(root, "c/juliet/three", "int main(void) { return 3; }\n")
            # Heap.set is part of both properties, Juliet.set of neither.
            write(root, "c/Heap.set", "# comment\na/*.yml\n")
            write(root, "c/Juliet.set", "juliet/*.yml\n")
            cases = {c["id"]: c for c in suites.svcomp(root, lambda key: key)}
            self.assertEqual(sorted(cases), [
                "c/a/one.yml#no-overflow", "c/a/one.yml#valid-memsafety",
                "c/a/two.yml#no-overflow", "c/a/two.yml#valid-memsafety"])
            bad = cases["c/a/one.yml#valid-memsafety"]
            self.assertEqual((bad["group"], bad["bad"], bad["args"]),
                             ("MemSafety/valid-deref", True, ["-m32"]))
            self.assertIn(457, bad["cwes"])
            clean = cases["c/a/two.yml#valid-memsafety"]
            self.assertEqual((clean["group"], clean["bad"]), ("MemSafety/correct", False))
            self.assertNotIn(457, clean["cwes"])

    def test_variant_names_share_a_family(self):
        for a, b in [
                ("c/loops/sum01_bug02.yml", "c/loop-acceleration/sum01-2.yml"),
                ("c/nla-digbench/geo1-ll.yml", "c/recursified_nla-digbench/recursified_geo2-ll.yml"),
                ("c/nla-digbench-scaling/egcd-ll_unwindbound10.yml", "c/nla-digbench/egcd.yml"),
                ("c/ldv-linux-3.0/module_get_put-drivers-net-slip.ko.cil.out-1.yml",
                 "c/ldv-validator-v0.6/linux-stable-1b-1-108_1a-drivers--net--slip.ko-entry_point.cil.out.yml"),
                ("c/list-simple/dll2c_append_equal.yml", "c/list-simple/dll2n_append_equal.yml"),
                ("c/openssl/s3_clnt.blast.01.i.cil-1.yml", "c/bitvector/s3_srvr_3.BV.c.cil.yml"),
                ("c/memsafety/test-0019_1-1.yml", "c/memsafety/test-0019_1-2.yml")]:
            self.assertEqual(suites.sv_family(a), suites.sv_family(b), (a, b))
        for a, b in [
                ("c/eca-rers2012/Problem01_label00.yml", "c/eca-rers2012/Problem02_label00.yml"),
                ("c/memsafety/test-0019_1-1.yml", "c/memsafety/test-0504_1.yml")]:
            self.assertNotEqual(suites.sv_family(a), suites.sv_family(b), (a, b))

    def test_same_or_nearly_same_text_shares_a_key(self):
        body = "".join("int value_%d = %d;\n" % (i, i) for i in range(30))
        other = "".join("long other_%d = %d;\n" % (i, i) for i in range(30))
        with tempfile.TemporaryDirectory() as root:
            sources = {"c/a/alpha.yml": "int main(void) { return 0; }\n",
                       "c/b/beta.yml": '# 1 "x.c"\nint main(void)\n{ return 0; /* same */ }\n',
                       "c/a/gamma.yml": body + "int last = 1;\n",
                       "c/b/delta.yml": body + "int last = 2;\n",
                       "c/a/omega.yml": other}
            tasks = {}
            for yml, text in sources.items():
                write(root, yml[:-4] + ".i", text)
                tasks[yml] = [os.path.join(root, yml[:-4] + ".i")]
            keys = suites.sv_split_keys(tasks)
            self.assertEqual(keys["c/a/alpha.yml"], keys["c/b/beta.yml"])
            self.assertEqual(keys["c/a/gamma.yml"], keys["c/b/delta.yml"])
            self.assertEqual(len(set(keys.values())), 3)


if __name__ == "__main__":
    unittest.main()
