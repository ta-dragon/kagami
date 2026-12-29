import os
import tempfile
import unittest

import suites


class SvcompReaderTest(unittest.TestCase):
    def test_properties_models_and_split(self):
        with tempfile.TemporaryDirectory() as root:
            c = os.path.join(root, "c")
            os.makedirs(os.path.join(c, "example"))
            with open(os.path.join(c, "Arrays.set"), "w") as f:
                f.write("example/*.yml\n")
            for suffix in ("1", "2"):
                directory = os.path.join(c, "example")
                with open(os.path.join(directory, "task-" + suffix + ".i"), "w") as f:
                    f.write("int main(void) { return 0; }\n")
                with open(os.path.join(directory, "task-" + suffix + ".yml"), "w") as f:
                    f.write("""input_files: 'task-%s.i'
properties:
  - property_file: ../properties/valid-memsafety.prp
    expected_verdict: false
    subproperty: valid-deref
  - property_file: ../properties/no-overflow.prp
    expected_verdict: true
  - property_file: ../properties/termination.prp
options:
  data_model: ILP32
""" % suffix)
            cases = list(suites.svcomp(root, lambda key: key))
            self.assertEqual(len(cases), 4)
            self.assertEqual(len({c["split"] for c in cases}), 1)
            self.assertTrue(all(c["args"] == ["-m32"] for c in cases))
            memory = [c for c in cases if c["group"] == "valid-memsafety"]
            self.assertTrue(all(c["bad"] and {119, 476, 416, 457} <= set(c["cwes"])
                                for c in memory))
            self.assertTrue(all(not c["bad"] for c in cases if c["group"] == "no-overflow"))


if __name__ == "__main__":
    unittest.main()
