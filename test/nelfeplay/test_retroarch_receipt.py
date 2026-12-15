import json
from pathlib import Path
import tempfile
import unittest
from retroarch_receipt import prepare
class ReceiptTest(unittest.TestCase):
    def test_isolation_and_probe(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)
            for name in ("retroarch","core.dll","DIABDAT.MPQ","engine.dll"):(root/name).write_bytes(name.encode())
            pack=root/"pack";pack.mkdir();(pack/"manifest.json").write_text("{}")
            output,r=prepare(root/"retroarch",root/"core.dll",root/"DIABDAT.MPQ",root/"run",root/"engine.dll",pack,"haven")
            self.assertEqual(r["status"],"prepared_not_run")
            self.assertTrue(r["probe_requested"])
            self.assertIn("devilutionx_nelfeplay_environment_probe = \"on\"",(output/"config/core.opt").read_text())
            self.assertEqual((output/"core/core.dll").read_bytes(),b"core.dll")
            self.assertEqual(json.loads((output/"receipt.json").read_text()),r)
            with self.assertRaises(FileExistsError):prepare(root/"retroarch",root/"core.dll",root/"DIABDAT.MPQ",output)
            self.assertEqual((root/"core.dll").read_bytes(),b"core.dll")
if __name__=="__main__":unittest.main()
