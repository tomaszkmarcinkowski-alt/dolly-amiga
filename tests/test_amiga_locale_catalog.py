"""Check the catalog binary's IFF/STRS structure and AmigaPL characters."""
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools/make_amiga_catalog.py"
SOURCE = ROOT / "locale/messages.def"
U32 = struct.Struct(">I")


def read_catalog(data):
    assert data[:4] == b"FORM" and data[8:12] == b"CTLG"
    assert U32.unpack_from(data, 4)[0] + 8 == len(data)
    chunks = {}
    at = 12
    while at < len(data):
        tag = data[at:at + 4]
        size = U32.unpack_from(data, at + 4)[0]
        at += 8
        assert tag not in chunks and at + size <= len(data)
        chunks[tag] = data[at:at + size]
        at += size + (size & 1)
    assert at == len(data)
    entries = {}
    at, strings = 0, chunks[b"STRS"]
    while at < len(strings):
        ident, size = struct.unpack_from(">II", strings, at)
        at += 8
        physical = (size + 3) & ~3
        cell = strings[at:at + physical]
        assert len(cell) == physical and size > 0 and b"\x00" in cell
        text, padding = cell.split(b"\x00", 1)
        assert not any(padding) and ident not in entries
        entries[ident] = text
        at += physical
    return chunks, entries


class CatalogTests(unittest.TestCase):
    def run_compiler(self, source, out, *options):
        return subprocess.run([sys.executable, TOOL, source, out, *options], capture_output=True, check=False)

    def test_preview_catalog_drawers(self):
        sys.path.insert(0, str(ROOT / "tools"))
        try:
            from package_locale_preview import catalog_paths
        finally:
            sys.path.pop(0)
        by_host = {host: guest for _, host, guest in catalog_paths()}
        self.assertEqual(len(by_host), 12)
        self.assertEqual(len(set(by_host.values())), 12)
        self.assertEqual(by_host["Catalogs/čeština/Dolly.catalog"],
                         b"Catalogs/\xe8e\xb9tina/Dolly.catalog")
        self.assertEqual(by_host["CatalogVariants/czech/X-ATO-E2/čeština/Dolly.catalog"],
                         b"CatalogVariants/czech/X-ATO-E2/\xc3e\xd3tina/Dolly.catalog")
        self.assertEqual(by_host["Catalogs/français/Dolly.catalog"],
                         b"Catalogs/fran\xe7ais/Dolly.catalog")
        for dialect in ("AmigaPL", "ISO-8859-2"):
            path = f"CatalogVariants/polski/{dialect}/Dolly.catalog"
            self.assertEqual(by_host[path], path.encode("ascii"))

    def test_release_source(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "Catalogs/polski/Dolly.catalog"
            run = self.run_compiler(SOURCE, path)
            self.assertEqual(run.returncode, 0, run.stderr)
            original = path.read_bytes()
            self.assertEqual(self.run_compiler(SOURCE, path).returncode, 0)
            self.assertEqual(path.read_bytes(), original)
        chunks, entries = read_catalog(original)
        self.assertEqual(chunks[b"LANG"], b"polski\x00")
        self.assertEqual(chunks[b"CSET"], bytes(32))
        self.assertEqual(chunks[b"FVER"], b"$VER: Dolly.catalog 1.0 (15.12.2026)\x00")
        self.assertEqual(entries[1], b"Ustawienia")
        self.assertEqual(entries[25], b"\xdar\xf3d\xeeo")
        self.assertEqual(entries[45], b"U\xfbyj")
        self.assertNotIn(11, entries)  # Identical fallback: Disk Vet.
        self.assertEqual(list(entries), sorted(entries))

    def test_all_variants(self):
        expected = {
            "polski": (b"polski", 0), "polski-iso": (b"polski", 5),
            "czech": (b"czech", 5), "čeština": (b"\xe8e\xb9tina", 5),
            "czech-e2": (b"czech", 0), "čeština-e2": (b"\xc3e\xd3tina", 0),
            "français": (b"fran\xe7ais", 4), "deutsch": (b"deutsch", 4),
            "suomi": (b"suomi", 4), "svenska": (b"svenska", 4), "italiano": (b"italiano", 4),
        }
        loaded = {}
        with tempfile.TemporaryDirectory() as temp:
            for name, (lang, codeset) in expected.items():
                with self.subTest(name=name):
                    out = Path(temp) / name / "Dolly.catalog"
                    run = self.run_compiler(SOURCE, out, "--language", name)
                    self.assertEqual(run.returncode, 0, run.stderr)
                    chunks, entries = read_catalog(out.read_bytes())
                    self.assertEqual(chunks[b"LANG"], lang + b"\x00")
                    self.assertEqual(chunks[b"CSET"], struct.pack(">I", codeset) + bytes(28))
                    self.assertTrue(set(entries).issubset(range(1, 1 + len(re.findall(r"^DOLLY_MESSAGE", SOURCE.read_text(), re.M)))))
                    self.assertGreater(len(entries), 45)
                    loaded[name] = entries
        self.assertEqual(loaded["polski-iso"][25], "Źródło".encode("iso8859_2"))
        self.assertNotEqual(loaded["polski-iso"][25], loaded["polski"][25])
        # A plain Disk Vet failure exposed a mixed AmigaPL/ISO display.
        # Both catalogs are correct in isolation; a Latin-2 font cannot
        # render the AmigaPL byte for the final Polish ć.
        self.assertEqual(loaded["polski"][527], b"Nie mo\xfbna otworzy\xea Disk Vet.")
        self.assertEqual(loaded["polski-iso"][527].decode("iso8859_2"),
                         "Nie można otworzyć Disk Vet.")
        self.assertIn("otworzyę", loaded["polski"][527].decode("iso8859_2"))
        self.assertEqual(loaded["czech"], loaded["čeština"])
        self.assertEqual(loaded["czech"][32], b"C\xedl...")
        self.assertEqual(loaded["czech-e2"], loaded["čeština-e2"])
        self.assertEqual(loaded["czech-e2"][32], b"C\xc9l...")
        self.assertEqual(loaded["czech"][52].decode("iso8859_2"), "Dolly - výběr fyzického zdroje")
        self.assertNotEqual(loaded["czech"][52], loaded["czech-e2"][52])

        # Save Log titles are native ASL text. Feedback fits in the same
        # on-screen and saved log row even with the longest severity prefix.
        for name, entries in loaded.items():
            for ident in range(864, 872):
                with self.subTest(name=name, save_log_message=ident):
                    self.assertIn(ident, entries)
                    self.assertNotIn(b"\n", entries[ident])
                    if ident <= 866:
                        self.assertLessEqual(len(entries[ident]), 64)
                    else:
                        self.assertLessEqual(len(b"[ERR!] " + entries[ident]) + 1, 116)
            self.assertIn(b"RAM:", entries[867])
            self.assertIn(b"RAM:", entries[868])

        for name, entries in loaded.items():
            with self.subTest(name=name, sfs_export=True):
                for ident in (872, 873, 874, 876):
                    self.assertLessEqual(len(entries[ident]), 64)
                prompt = entries[875] % (4294967295,)
                self.assertIn(b".unverified", prompt)
                self.assertEqual(prompt.count(b"\n"), 2)
                self.assertLessEqual(len(prompt) + 1, 371)

        for name, entries in loaded.items():
            for ident in range(877, 887):
                with self.subTest(name=name, rdb_survey_message=ident):
                    limit = 116 - len(b"[LIMIT] ") - 1 if ident == 879 else 80
                    self.assertLessEqual(len(entries[ident]), limit)
                    self.assertNotIn(b"\n", entries[ident])

        # Emulate both large/high-capacity conditions with maximum path
        # fields and numbers. Transfer formats this into a 700-byte buffer
        # before Warning Review wraps it; check the encoded bytes, not Unicode.
        english = {}
        for line in SOURCE.read_text(encoding="utf-8").splitlines():
            match = re.fullmatch(r'DOLLY_MESSAGE\((20[2-5]), \w+, "((?:[^"\\]|\\.)*)"\)', line)
            if match:
                english[int(match[1])] = json.loads('"' + match[2] + '"').encode("ascii")
        longest_uint = b"18446744073709551615"
        for name, entries in {"builtin": {}, **loaded}.items():
            text = {ident: entries.get(ident, fallback) for ident, fallback in english.items()}
            for boundary in (203, 204):
                with self.subTest(name=name, warning=boundary):
                    warning = text[205] % (text[202], text[boundary], b"s" * 91,
                                           b"d" * 111, longest_uint, longest_uint)
                    self.assertLessEqual(len(warning) + 1, 700)
                    self.assertIn(b"s" * 90 + b"\n", warning)
                    self.assertIn(b"d" * 110 + b"\n", warning)
                    self.assertIn(longest_uint, warning)
                    self.assertIn(b"ShapeShifter", warning)

        # Test the numbered-part Warning Review with the longest
        # representable filename/part numbers and all possible diagnostics.
        fallback = {}
        for line in SOURCE.read_text(encoding="utf-8").splitlines():
            match = re.fullmatch(r'DOLLY_MESSAGE\((\d+), (REST_PART\w+), "((?:[^"\\]|\\.)*)"\)', line)
            if match:
                fallback[int(match[1])] = json.loads('"' + match[3] + '"').encode("ascii")
        for name, entries in {"builtin": {}, **loaded}.items():
            text = {ident: entries.get(ident, english) for ident, english in fallback.items()}
            counter = (4294967295, 4294967295)
            self.assertLessEqual(len(text[833].replace(b"%lu", b"%u") % counter) + 1, 46)
            for reason in (*range(835, 842), 844):
                for ident, limit in ((834, 279), (843, 240)):
                    with self.subTest(name=name, warning=ident, reason=reason):
                        warning = text[ident].replace(b"%lu", b"%u") % (
                            *counter, b"f" * 279, text[reason])
                        self.assertLessEqual(len(warning) + 1, 400)
                        self.assertIn(b'"' + b"f" * limit + b'"', warning)
                        self.assertTrue(warning.endswith(text[reason]))

        # Disk Vet stores the report text, including its severity prefix, in
        # a 116-byte row. Check the packed catalogs with full ULONG values.
        bounded = {"VET4_SCAN", "VET4_READER", "VET4_BAD_MDB", "VET4_READ_ERROR",
                   "VET4_BAD_EXTENT", "VET4_BITMAP_FMT", "VET4_FREE_BOTH_FMT",
                   "VET4_FREE_ONE_FMT", "VET4_FREE_FLAGS_FMT", "VET4_OPEN_SOURCE",
                   "VET4_SIZE_ACCESS", "VET4_READER_MEMORY", "VET4_SOURCE_INFO"}
        for line in SOURCE.read_text(encoding="utf-8").splitlines():
            match = re.fullmatch(r'DOLLY_MESSAGE\((\d+), (VET4_\w+), "([^"]+)"\)', line)
            if not match or match[2] not in bounded:
                continue
            ident, key, fallback = int(match[1]), match[2], match[3].encode("ascii")
            for name, entries in {"builtin": {}, **loaded}.items():
                with self.subTest(name=name, key=key):
                    shown = entries.get(ident, fallback)
                    self.assertEqual(re.findall(rb"%\w+", shown), re.findall(rb"%\w+", fallback))
                    shown = shown.replace(b"%lu", b"4294967295").replace(b"%08lX", b"FFFFFFFF")
                    self.assertLessEqual(len(b"[ERR!] " + shown) + 1, 116)

        # Amiga LONG/ULONG and LBA maxima for the real RDB review. Include
        # the optional fields note and both absent/present settings paths.
        definitions = {key: (int(ident), json.loads(english).encode("ascii"))
                       for ident, key, english in re.findall(
                           r'^DOLLY_MESSAGE\((\d+), (\w+), ("(?:[^"\\]|\\.)*")\)$',
                           SOURCE.read_text(encoding="utf-8"), re.M)}
        for name, entries in {"builtin": {}, **loaded}.items():
            def text(key):
                ident, fallback = definitions[key]
                return entries.get(ident, fallback)

            def fmt(key, *args):
                pattern = rb"%(?:\.[0-9]+|0[0-9]+)?l?[sudX]"
                self.assertEqual(re.findall(pattern, text(key)),
                                 re.findall(pattern, definitions[key][1]))
                return re.sub(rb"%(0[0-9]+)?l([udX])", rb"%\1\2", text(key)) % args

            with self.subTest(name=name, warning="RDB PART"):
                u32, lba = 4294967295, b"18446744073709551615"
                rows = (fmt("VET_RDB_SCAN_RANGE", 255, lba, lba, lba),
                        fmt("VET_RDB_SURVIVING_LOG", u32, b"x" * 31, u32),
                        fmt("VET_RDB_SETTINGS_CONFLICT", u32, u32, lba),
                        fmt("VET_RDB_GEOMETRY_CONFLICT", u32, lba),
                        *(fmt("VET_RDB_RELATION", text(key), lba) for key in
                          ("VET_RDB_NESTED", "VET_RDB_INSIDE", "VET_RDB_OVERLAP")))
                draft_rows = (
                    fmt("VET_RDB_DRAFT_PART_LOG", u32, b"x" * 31, u32, u32),
                    fmt("VET_RDB_DRAFT_PROPOSED", b"RDSK", u32),
                    *(text(key) for key in ("VET_RDB_DRAFT_PLACEMENT_NONE",
                        "VET_RDB_DRAFT_CAPTURE", "VET_RDB_DRAFT_PLUGIN",
                        "VET_RDB_DRAFT_VERIFY", "VET_RDB_DRAFT_ACTION_HINT",
                        "VET_RDB_DRAFT_NEEDS_PLAN", "VET_RDB_DRAFT_SOURCE_CHANGED",
                        "VET_RDB_DRAFT_NAME_COLLISION", "VET_RDB_DRAFT_ALLOC",
                        "VET_RDB_EXPORT_OK", "VET_RDB_EXPORT_FAILED")))
                self.assertIn(b"MaxTransfer $FFFFFFFF", draft_rows[0])
                self.assertIn(b"Mask $FFFFFFFF", draft_rows[0])
                self.assertIn(b"RDSK", draft_rows[1])
                for action, effect in (("RESTORE", "RESTORE"), ("WRITE", "WRITE")):
                    for medium in ("DISK", "IMAGE"):
                        warning = fmt("RDBW_WARNING_FMT", text("RDBW_"+action+"_ACTION"),
                                      text("RDBW_"+medium), b"p"*255, u32, u32,
                                      text("RDBW_"+effect+"_EFFECT"))
                        self.assertLessEqual(len(warning)+1, 512)
                        self.assertIn(b"LBA 4294967295-4294967295", warning)
                        self.assertTrue(warning.endswith(text("RDBW_"+effect+"_EFFECT")))
                consent = fmt("SFSL_HDF_CONSENT", u32)
                self.assertLessEqual(len(consent)+1, 384)
                self.assertIn(b".unverified", consent)
                self.assertIn(b"Recovery-manifest.txt", consent)
                for key in ("CLOSE", "RESOLVE", "LONG", "MKDIR", "ISOLATE", "SEPARATE", "OPEN",
                            "WRITE", "DISCARD_FILE", "DISCARD_DRAWER", "CONFIRM_DRAWER", "FINALIZE_DRAWER"):
                    error = fmt("SFSL_TARGET_ERR", text("SFSL_"+key), -2147483648)
                    self.assertLessEqual(len(b"[ERR!] "+error)+1, 116)
                for key in ("SFSL_HDF_FILES", "SFSL_EXPORT_FILES"):
                    row = fmt(key, u32, b"path"*60)
                    self.assertLessEqual(len(b"[INFO] "+row)+1, 116)
                self.assertLessEqual(len(fmt("UNDL_EXPORT_COUNTS", u32, u32,
                                             text("UNDL_EXPORT_TARGET"), b"p"*250))+1, 320)
                for args in (("UNDL_FILE_LEAD", b"p"*45, u32),
                             ("UNDL_CURRENT", u32, u32, u32), ("UNDL_FREE", u32, u32)):
                    self.assertLessEqual(len(b"[INFO] Block 4294967295: "+fmt(*args))+1, 116)
                preview = fmt("VETRC_DRAFT_PREVIEW", u32, u32,
                              text("VET2_HISTORICAL_NOT_VERIFIED"))
                for note in ("VETRC_DRAFT_ABRT", "VETRC_DRAFT_REFERENCE", "VETRC_DRAFT_NO_WRITE"):
                    self.assertLessEqual(len(preview+text(note))+1, 310)
                rows_from_picker = (
                    fmt("VETRC_PICK_NEEDS", u32, b"p"*31, b"rdb_recovery.plugin"),
                    fmt("VETRC_PICK_PART_CAPACITY", u32, b"p"*31, b"OFS", 255, lba))
                for row in rows_from_picker:
                    self.assertLessEqual(len(row)+1, 100)
                # Final preflights reserve a separate full-identity row
                # when the display summary shortens either endpoint.
                src, dst, erase = b"s"*90, b"d"*95, b"d"*48
                medium, amount, resize = b"p"*109, b"9"*39, b"r"*95
                operation = max((text("RESTORE_IMAGE"), text("SECTOR_COPY")), key=len)
                verify = max((text("XFER4_VERIFY_ON"), text("XFER4_VERIFY_OFF")), key=len)
                suffix = fmt("XFER4_APPROVE_ERASE", max((text("XFER_PROCEED"),
                             text("RESUME")), key=len), erase, text("XFER4_BACKUP"))
                create = [
                    ("APPLE", fmt("XFER4_APPROVE_APPLE", max((text("XFER4_BUILD_TITLE"),
                        text("XFER4_COPY_APPLE")), key=len), src[:80], dst[:80], lba, text("XFER4_APPLE_TAIL"), medium)),
                    ("HFS_RESIZE", fmt("XFER4_APPROVE_HFS_RESIZE", text("XFER4_RESIZE_FILEDISK"),
                                       lba, lba, dst, lba)),
                    ("HFS_CONVERT", fmt("XFER_HFS_APPROVE_CONVERT", text("XFER_HFS_FILENAME_CE"),
                       fmt("XFER_HFS_OMITTED_COUNT", u32), dst, lba, lba)),
                    ("RESUME", fmt("XFER4_APPROVE_RESUME", operation, src, dst, lba, lba, lba)),
                    ("WHOLE", fmt("XFER4_APPROVE_WHOLE", operation, src, dst, medium, lba, verify)),
                    ("RESIZE", fmt("XFER4_APPROVE_RESIZE", src, dst, amount, amount, resize, verify)),
                    ("SMART", fmt("XFER4_APPROVE_SMART", src, dst, amount, lba, verify, amount,
                         max((text("XFER4_SMART_PFS"), text("XFER4_SMART_SFS")), key=len))),
                    ("RAW", fmt("XFER4_APPROVE_RAW", operation, src, dst, lba, lba, verify))]
                for branch, reason in create:
                    with self.subTest(name=name, overwrite=branch):
                        self.assertLessEqual(len(reason+suffix)+1, 760)
                self.assertLessEqual(len(fmt("XFER_SHAPE_APPROVAL", text("XFER_SHAPE_LARGE"),
                    max((text("XFER_SHAPE_HIGH"), text("XFER_SHAPE_CROSS")), key=len),
                    src, dst, lba, lba))+1, 760)
                self.assertLessEqual(len(b"%s: %s\n%s: %s" % (
                    text("SOURCE"), b"s"*255, text("DESTINATION"), b"d"*255))+1, 640)
                self.assertLessEqual(len(fmt("IMGRC_SPLIT_DETAILS", 65535, b"0xFFFFFFFF",
                    max((text("IMGRC_SIZE_ESTIMATE"), text("IMGRC_SIZE_EXACT")), key=len), lba,
                    max((text("IMGRC_FILE_LIMIT"),text("IMGRC_CHUNK_LIMIT")),key=len),lba,
                    text("IMGRC_UNCOMPRESSED")))+1,420)
                self.assertLessEqual(len(fmt("IMGRC_SPACE_DETAILS", text("IMGRC_UP_TO"), lba, lba,
                    lba, text("IMGRC_UP_TO"), lba, text("IMGRC_OVERHEAD")))+1,420)
                self.assertLessEqual(len(fmt("IMGRC_RETRY_CONFIRM", b"p"*255))+1,340)
                self.assertLessEqual(len(fmt("IMGRC_RAW_DEST", lba, b"p"*255))+1,420)
                for row in rows+draft_rows:
                    self.assertLessEqual(len(b"[LIMIT] " + row) + 1, 116)
                for optional in ((b"4294967295", b"4294967295", b"$FFFFFFFF"),
                                 (text("VET_RDB_NOT_RECORDED"),) * 3):
                    body = fmt("VET_RDB_PART_DETAILS", u32, b"x" * 31, 255,
                               lba, lba, u32, u32, u32, u32,
                               text("VET3_YES"), text("VET3_NO"), -2147483648,
                               *([u32] * 8), *optional, text("VET_RDB_EXTRA_FIELDS"))
                    self.assertLessEqual(len(body) + 1, 672)
                    self.assertIn(b"DOS/255", body)
                    for label in (b"MaxTransfer", b"Mask", b"BootPri", b"BufMemType",
                                  b"Interleave", b"HostID", b"DevFlags", b"BootBlocks"):
                        self.assertIn(label, body)
                    self.assertTrue(body.endswith(text("VET_RDB_EXTRA_FIELDS")))

        for name, entries in loaded.items():
            with self.subTest(name=name, warning="HFS restore"):
                sectors = entries[738]
                self.assertEqual(re.findall(rb"%\w+", sectors), [b"%lu", b"%lu"])
                sectors = sectors.replace(b"%lu", b"4294967295")
                self.assertLessEqual(len(sectors) + 1, 112)
                self.assertLessEqual(len(b" ".join((sectors, entries[736]))) + 1, 240)
                for state in (733, 734, 735):
                    self.assertLessEqual(len(b" ".join((sectors, entries[state], entries[737]))) + 1, 240)
                self.assertNotEqual(entries[739], entries[740])

        for line in SOURCE.read_text(encoding="utf-8").splitlines():
            match = re.fullmatch(r'DOLLY_MESSAGE\((\d+), ((?:VET7_|HFS_DIAG_|HFTX_|HFTXP_)\w+), "([^"]+)"\)', line)
            if not match or match[2].endswith("_TITLE") or match[2] in {"HFTX_SELECT", "HFTX_SAVE"}:
                continue
            ident, key, fallback = int(match[1]), match[2], match[3].encode("ascii")
            prefix = b"[LIMIT] CNID 4294967295: " if key.startswith("HFS_DIAG_GRAPH_") else b"[ERR!] "
            for name, entries in {"builtin": {}, **loaded}.items():
                with self.subTest(name=name, key=key):
                    shown = entries.get(ident, fallback)
                    self.assertLessEqual(len(prefix + shown) + 1, 116)
                    if key.startswith(("HFTX_", "HFTXP_")):
                        suffix = entries.get(808, b"Reselect the FileDisk.")
                        self.assertLessEqual(len(shown) + 1 + len(suffix) + 1, 192)

    def test_rdb_draft_legacy_text_coverage(self):
        plan = (ROOT / "src/dolly_rdb_rebuild_plan.c").read_text(encoding="utf-8")
        native = (ROOT / "amiga/dolly_amiga_disk_vet.c").read_text(encoding="utf-8")
        exact = set(re.findall(r'(?:why=|return )"([^"]+)";', plan))
        start = native.index("static const char *rdb_draft_diagnostic(")
        end = native.index("static void run_recovery(", start)
        ids = set(re.findall(r'DOLLY_MSG_(VET_RDB_DRAFT_\w+)', native[start:end]))
        by_id = dict(re.findall(r'DOLLY_MESSAGE\(\d+, (VET_RDB_DRAFT_\w+), "([^"]+)"\)',
                                SOURCE.read_text(encoding="utf-8")))
        self.assertTrue(exact)
        self.assertEqual({by_id[key] for key in ids}, exact)
        self.assertIn("return original;", native[start:end])

    def test_hftx_legacy_text_coverage(self):
        catalog = dict(re.findall(r'DOLLY_MESSAGE\(\d+, (HFTXP_\w+), "([^"]+)"\)',
                                  SOURCE.read_text(encoding="utf-8")))
        portable = (ROOT / "src/dolly_hfs_thread_journal.c").read_text(encoding="utf-8")
        runtime = (ROOT / "amiga/dolly_hfs_plugin_runtime.c").read_text(encoding="utf-8")
        literals = set(re.findall(r'(?:return |error=)"([^"]+)";', portable))
        literals.update(re.findall(r'why="((?:Cannot encode the verified|Invalid HFS thread restore)[^"]+)";',
                                   runtime))
        self.assertTrue(literals)
        self.assertEqual(set(catalog.values()), literals)
        mapping = (ROOT / "amiga/dolly_amiga_hfs_locale.h").read_text(encoding="utf-8")
        self.assertEqual(set(re.findall(r'DOLLY_MSG_(HFTXP_\w+)', mapping)), set(catalog))

    def test_reject_duplicate_and_unencodable_strings(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            out = root / "invalid.catalog"
            trans = root / "test.tsv"
            for text in ["SETTINGS\tPróba\nSETTINGS\tDuplikat", "SETTINGS\tПример",
                         "SETTINGS\tBad\x00", "UNKNOWN\tPróba"]:
                trans.write_text(text, encoding="utf-8")
                self.assertNotEqual(self.run_compiler(SOURCE, out, "--translation", trans).returncode, 0)
                self.assertFalse(out.exists())

    def test_catcomp_export(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            run = self.run_compiler(SOURCE, root / "Dolly.catalog", "--language", "polski-iso",
                                    "--catcomp-dir", root / "catcomp")
            self.assertEqual(run.returncode, 0, run.stderr)
            descriptor = (root / "catcomp/Dolly.cd").read_text(encoding="ascii")
            self.assertIn("SETTINGS (1//)\nSettings\n", descriptor)
            ct = (root / "catcomp/Dolly.ct").read_text(encoding="iso8859_2")
            self.assertIn("## language polski\n## codeset 5\n", ct)
            self.assertIn("SOURCE\nŹródło\n", ct)


if __name__ == "__main__":
    unittest.main()
