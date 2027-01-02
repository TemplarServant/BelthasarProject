#!/usr/bin/env python3
"""ROM-free regression checks for the build driver and macOS packager.

Run with python3 -m unittest discover -s tests. Build integration checks require
CMake, Ninja and a C compiler on macOS/Linux; packaging checks use fake data.
"""

import contextlib
import errno
import importlib.util
import io
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock


def load_tool(name):
    path = Path(__file__).resolve().parent.parent / "tools" / (name + ".py")
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


build = load_tool("build")
package = load_tool("package_macos")
BUNDLE_ID = "io.github.TemplarServant.BelthasarProject"


class CMakeReplyChecks(unittest.TestCase):
    def test_missing_or_invalid_source_metadata_fails_closed(self):
        with tempfile.TemporaryDirectory() as temporary, \
                mock.patch.object(build, "BUILD", temporary):
            reply = Path(temporary) / ".cmake/api/v1/reply"
            for metadata in (None, "not JSON", "{}"):
                with self.subTest(metadata=metadata):
                    if metadata is not None:
                        reply.mkdir(parents=True, exist_ok=True)
                        (reply / "index-2000-01-01.json").write_text(metadata)
                    with contextlib.redirect_stdout(io.StringIO()) as output, \
                            self.assertRaises(SystemExit) as raised:
                        build.configured_source_lists()
                    self.assertEqual(raised.exception.code, 1)
                    self.assertIn("BUILD FAILED", output.getvalue())


class PackagingChecks(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.build = self.root / "build"
        self.build.mkdir()
        (self.build / "Belthasar.exe").write_bytes(b"synthetic engine")
        patch = mock.patch.multiple(package, ROOT=self.root, BUILD=self.build)
        patch.start()
        self.addCleanup(patch.stop)

    def make_previous_app(self, path):
        contents = path / "Contents"
        contents.mkdir(parents=True)
        (contents / "Info.plist").write_bytes(plistlib.dumps({"CFBundleIdentifier": BUNDLE_ID}))
        marker = contents / "personal-state"
        marker.write_bytes(b"synthetic state to preserve")
        return marker

    def package_to(self, output):
        with mock.patch.object(sys, "argv", ["package_macos.py", "--output", str(output)]), \
                mock.patch.object(package.platform, "system", return_value="Darwin"), \
                mock.patch.object(package.shutil, "copy2", side_effect=OSError("synthetic staging failure")), \
                contextlib.redirect_stderr(io.StringIO()):
            return package.main()

    def test_staging_destinations_are_rejected_before_deletion(self):
        for relative in ("Belthasar.app", "Previous.app", "nested/Previous.app"):
            with self.subTest(output=relative):
                output = self.build / "macos-staging" / relative
                marker = self.make_previous_app(output)
                with self.assertRaises(SystemExit) as raised:
                    self.package_to(output)
                self.assertEqual(raised.exception.code, 2)
                self.assertEqual(marker.read_bytes(), b"synthetic state to preserve")

    def test_symlink_into_staging_is_rejected(self):
        output = self.build / "macos-staging" / "Previous.app"
        marker = self.make_previous_app(output)
        alias = self.root / "Alias.app"
        try:
            alias.symlink_to(output, target_is_directory=True)
        except OSError as error:
            self.skipTest("symlinks unavailable: " + str(error))
        with self.assertRaises(SystemExit) as raised:
            self.package_to(alias)
        self.assertEqual(raised.exception.code, 2)
        self.assertEqual(marker.read_bytes(), b"synthetic state to preserve")

    def test_external_app_survives_failed_staging(self):
        marker = self.make_previous_app(self.root / "saved" / "Previous.app")
        with self.assertRaisesRegex(OSError, "synthetic staging failure"):
            self.package_to(marker.parent.parent)
        self.assertEqual(marker.read_bytes(), b"synthetic state to preserve")

    def complete_package_to(self, output):
        files = {
            "platform/macos/Info.plist": plistlib.dumps({
                "CFBundleIdentifier": BUNDLE_ID,
                "CFBundleShortVersionString": "0.0.0", "CFBundleVersion": "1"}),
            "LICENSE": b"synthetic license",
            "snes/LICENSE.LakeSnes.txt": b"synthetic license",
            "vorbis/LICENSE.txt": b"synthetic license",
        }
        for name, content in files.items():
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(content)
        with mock.patch.object(sys, "argv", ["package_macos.py", "--output", str(output)]), \
             mock.patch.object(package.platform, "system", return_value="Darwin"), \
             mock.patch.object(package, "dependencies", return_value=[]), \
             mock.patch.object(package, "rpaths", return_value=[]), \
             mock.patch.object(package, "source_revision", return_value=(None, None)), \
             mock.patch.object(package, "run", return_value=""), \
             contextlib.redirect_stdout(io.StringIO()):
            return package.main()

    def test_destination_copy_failure_preserves_previous_app(self):
        output = self.root / "saved" / "Previous.app"
        marker = self.make_previous_app(output)
        with mock.patch("os.rename", side_effect=OSError(errno.EXDEV, "another volume")), \
             mock.patch.object(package.shutil, "copytree", side_effect=OSError("destination full")), \
             self.assertRaisesRegex(OSError, "destination full"):
            self.complete_package_to(output)
        self.assertEqual(marker.read_bytes(), b"synthetic state to preserve")

    def test_successful_package_replaces_previous_app(self):
        output = self.root / "saved" / "Previous.app"
        marker = self.make_previous_app(output)
        self.assertEqual(self.complete_package_to(output), 0)
        self.assertFalse(marker.exists())
        self.assertEqual((output / "Contents/MacOS/Belthasar").read_bytes(), b"synthetic engine")

    def test_destination_rename_failure_restores_previous_app(self):
        output = (self.root / "saved" / "Previous.app").resolve()
        marker = self.make_previous_app(output)
        real_rename = Path.rename
        failed = False

        def rename(source, destination):
            nonlocal failed
            if Path(destination) == output and not failed:
                failed = True
                raise OSError("destination rename failed")
            return real_rename(source, destination)

        with mock.patch.object(Path, "rename", new=rename), \
             self.assertRaisesRegex(OSError, "destination rename failed"):
            self.complete_package_to(output)
        self.assertEqual(marker.read_bytes(), b"synthetic state to preserve")

    def test_failed_restore_keeps_backup_for_recovery(self):
        output = (self.root / "saved" / "Previous.app").resolve()
        self.make_previous_app(output)
        real_rename = Path.rename

        def rename(source, destination):
            if Path(destination) == output:
                raise OSError("destination unavailable")
            return real_rename(source, destination)

        with mock.patch.object(Path, "rename", new=rename), \
             self.assertRaisesRegex(RuntimeError, "Previous app kept at"):
            self.complete_package_to(output)
        backups = list(output.parent.glob(".chrono-trigger-*/previous.app/Contents/personal-state"))
        self.assertEqual(len(backups), 1)
        self.assertEqual(backups[0].read_bytes(), b"synthetic state to preserve")


@unittest.skipUnless(os.name != "nt" and shutil.which("cmake") and shutil.which("ninja"),
                     "build integration requires macOS/Linux with CMake and Ninja on PATH")
class BuildFreshnessChecks(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.output = self.root / "build"
        patch = mock.patch.multiple(build, ROOT=str(self.root), BUILD=str(self.output),
                                    STAMP_PATH=str(self.output / ".ctbuildstamp.json"))
        patch.start()
        self.addCleanup(patch.stop)
        (self.root / "CMakeLists.txt").write_text('''cmake_minimum_required(VERSION 3.15)
project(host_tools_fixture C)
add_executable(ct main.c)
set_target_properties(ct PROPERTIES SUFFIX ".exe")
target_sources(ct PRIVATE helper.c)
option(EXTRA_SOURCE "" ON)
if(EXTRA_SOURCE)
  target_sources(ct PRIVATE enabled.c)
else()
  target_sources(ct PRIVATE disabled.c)
endif()
target_sources(ct PRIVATE "$<$<PLATFORM_ID:Darwin>:mac.c>"
                          "$<$<NOT:$<PLATFORM_ID:Darwin>>:other.c>")
add_executable(ct_viewer viewer.c)
set_target_properties(ct_viewer PROPERTIES SUFFIX ".exe")
''')
        (self.root / "main.c").write_text("int value(void); int main(void) { return value(); }\n")
        (self.root / "helper.c").write_text("int value(void) { return 3; }\n")
        for name in ("enabled", "disabled", "mac", "other"):
            (self.root / (name + ".c")).write_text("int " + name + "(void) { return 0; }\n")
        (self.root / "viewer.c").write_text("int main(void) { return 0; }\n")

    def run_build(self, target="ct"):
        output = io.StringIO()
        # Keep the fixture's configuration independent of the caller's settings.
        with mock.patch.dict(os.environ, {"CT_BUILD_TYPE": "RelWithDebInfo"}), \
                contextlib.redirect_stdout(output):
            result = build.main([] if target is None else [target])
        self.assertEqual(result, 0, output.getvalue())
        return output.getvalue()

    def stamp(self):
        return json.loads((self.output / ".ctbuildstamp.json").read_text())["targets"]

    def test_configured_sources_and_requested_target_are_preserved(self):
        self.run_build()
        sources = self.stamp()["ct"]["sources"]
        active = "mac.c" if sys.platform == "darwin" else "other.c"
        inactive = "other.c" if sys.platform == "darwin" else "mac.c"
        self.assertEqual(set(sources), {"main.c", "helper.c", "enabled.c", active})
        self.assertNotIn(inactive, sources)
        self.assertNotIn("ct_viewer", self.stamp())
        self.assertFalse((self.output / "ct_viewer.exe").exists())

    def test_configured_target_does_not_need_pkg_config(self):
        real_which = shutil.which
        with mock.patch.object(build.shutil, "which", side_effect=lambda name:
                               None if name == "pkg-config" else real_which(name)):
            self.run_build("ct_viewer")
        self.assertIn("ct_viewer", self.stamp())
        self.assertEqual(subprocess.run([str(self.output / "ct_viewer.exe")]).returncode, 0)

    def test_all_configured_targets_are_verified_without_pkg_config(self):
        real_which = shutil.which
        with mock.patch.object(build.shutil, "which", side_effect=lambda name:
                               None if name == "pkg-config" else real_which(name)):
            self.run_build(None)
        self.assertEqual(set(self.stamp()), {"ct", "ct_viewer"})

    def test_unconfigured_target_is_rejected_even_with_old_executable(self):
        self.run_build("ct_viewer")
        cmake = self.root / "CMakeLists.txt"
        cmake.write_text(cmake.read_text().replace(
            'add_executable(ct_viewer viewer.c)\nset_target_properties(ct_viewer PROPERTIES SUFFIX ".exe")\n', ''))
        self.assertTrue((self.output / "ct_viewer.exe").is_file())
        with self.assertRaises(SystemExit) as raised:
            self.run_build("ct_viewer")
        self.assertEqual(raised.exception.code, 2)

    def test_stale_mtime_edit_in_target_sources_rebuilds_executable(self):
        self.run_build()
        executable = self.output / "ct.exe"
        self.assertEqual(subprocess.run([str(executable)]).returncode, 3)
        helper = self.root / "helper.c"
        old = helper.stat()
        helper.write_text("int value(void) { return 4; }\n")
        os.utime(helper, ns=(old.st_atime_ns, old.st_mtime_ns))
        output = self.run_build()
        self.assertIn("CLOCK-SKEW TRAP", output)
        self.assertEqual(subprocess.run([str(executable)]).returncode, 4)

    def test_older_stamp_accepts_newly_tracked_sources(self):
        self.run_build()
        stamp_path = self.output / ".ctbuildstamp.json"
        stamp = json.loads(stamp_path.read_text())
        sources = stamp["targets"]["ct"]["sources"]
        stamp["targets"]["ct"]["sources"] = {"main.c": sources["main.c"]}
        stamp_path.write_text(json.dumps(stamp))
        self.run_build()
        self.assertIn("helper.c", self.stamp()["ct"]["sources"])

    def test_older_stamp_rebuilds_newly_tracked_stale_source(self):
        self.run_build()
        stamp_path = self.output / ".ctbuildstamp.json"
        stamp = json.loads(stamp_path.read_text())
        del stamp["targets"]["ct"]["sources"]["helper.c"]
        stamp_path.write_text(json.dumps(stamp))
        helper = self.root / "helper.c"
        old = helper.stat()
        helper.write_text("int value(void) { return 4; }\n")
        os.utime(helper, ns=(old.st_atime_ns, old.st_mtime_ns))
        self.run_build()
        self.assertEqual(subprocess.run([str(self.output / "ct.exe")]).returncode, 4)


class EnemyActionsChecks(unittest.TestCase):
    """tools/enemy_actions.py on a script made up here: no byte of the game."""

    @classmethod
    def setUpClass(cls):
        cls.tool = load_tool("enemy_actions")

    def rom(self):
        """Enemy 05: its own turn blows (op 01) or uses 33 (op 09); its answer to a hit is 44 (op 07)."""
        t, rom = self.tool, bytearray(0x400000)
        for op, n in ((0x01, 3), (0x07, 4), (0x09, 5)):
            rom[t.ENTRY_LENGTHS + op] = n
        rom[t.AI_TABLE + 10:t.AI_TABLE + 12] = b"\x00\x90"
        rom[t.BLOW_A + 6 * 5] = 0x21
        script = b"\1\0\0\0\xfe" b"\x01\0\0" b"\x09\x33\0\0\0" b"\xff" b"\2\0\0\0\xfe" b"\x07\0\x44\0" b"\xff"
        rom[0x0C9000:0x0C9000 + len(script)] = script
        return bytes(rom)

    def test_the_actions_and_their_entries_are_read_from_the_script(self):
        rom = self.rom()
        self.assertEqual(self.tool.startable(rom, [5]), {("blow", 0x21): {5: {1}}, ("tech", 0x33): {5: {1}}, ("tech", 0x44): {5: {2}}})
        self.assertEqual([self.tool.entry_for(rom, 5, a) for a in (("blow", 0x21), ("tech", 0x33), ("tech", 0x44), ("tech", 0x21))],
                         [0x9005, 0x9008, 0x9013, None])

    def test_a_fight_that_did_not_start_is_not_a_pass(self):
        span, want = (10, 20, "tech", 3, 0x33), ("tech", 0x33)
        good = {f: False for f in range(5, 30)}
        self.assertTrue(self.tool.verdict("x", want, {3}, [span], [span], good, 40)[1])
        for cart, port, bad, total in (([], [], good, 40), ([span], [], good, 40), ([], [span], good, 40), ([span], [span], {}, 40),
                                       ([span], [(11,) + span[1:]], good, 40), ([span], [span], good, 20),
                                       ([span], [span], {**good, 12: True}, 40)):
            self.assertFalse(self.tool.verdict("x", want, {3}, cart, port, bad, total)[1])
        self.assertIn("NOT COMPARED", self.tool.verdict("x", want, {3}, [], [], good, 40)[0])


class RouteStateChecks(unittest.TestCase):
    """A state of the playthrough's route that is not there is a SKIP; a peek that fails is an error that says why."""

    @classmethod
    def setUpClass(cls):
        cls.playthrough = load_tool("playthrough")
        cls.regress = load_tool("regress")

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.states = self.root / "states"
        self.states.mkdir()
        patch = mock.patch.object(self.playthrough, "STATES", str(self.states))
        patch.start()
        self.addCleanup(patch.stop)

    def stop_line(self, call, *args):
        with self.assertRaises(SystemExit) as raised:
            call(*args)
        return str(raised.exception.code)

    def test_missing_route_state_is_graded_as_a_skip(self):
        raw = str(self.root / "seed.raw")
        for call, args in ((self.playthrough.need_state, ()), (self.playthrough.peek_wram, (raw,)),
                           (self.playthrough.oracle_play, ([(0, 1)], str(self.root / "end.state")))):
            line = self.stop_line(call, str(self.states / "07_merchant.state"), *args)
            self.assertRegex(line, r"^route state .*states/07_merchant\.state does not exist: SKIP$")
            result = self.regress.grade({"expect": ["never printed"]}, "a line\r\n" + line + "\r\n", 1.0)
            self.assertEqual(result["status"], "SKIP")
            self.assertIn("07_merchant.state", result["note"])

    def test_a_result_printed_before_the_stop_is_not_hidden(self):
        stop = "route state saves/playthrough/07_merchant.state does not exist: SKIP\n"
        check = {"expect": ["leg a SAME"], "pin": ["^leg . (SAME|DIFFERENT)"]}
        for before in ("leg a SAME\n", "leg a DIFFERENT\n"):
            result = self.regress.grade(check, before + stop, 1.0)
            self.assertEqual(result["status"], "FAIL")
            self.assertIn("07_merchant.state", result["note"])
        self.assertEqual(self.regress.grade(check, "a note\n" + stop, 1.0)["status"], "SKIP")

    CMP = {"expect": ["playthrough: 01_a SAME -- x", "playthrough: 3/3 legs SAME"], "pin": ["^playthrough: [0-9]"]}

    def compare(self, legs):
        """cmp_many over {name: verdict line, or None for a leg whose state is not there}, graded as the suite does."""
        names = list(legs)

        def one(k):
            if legs[names[k]] is None:
                return "", 1, "route state saves/playthrough/%s.state does not exist: SKIP\n" % names[k]
            line = "playthrough: %s %s -- x\n" % (names[k], legs[names[k]])
            return line + "playthrough: %d/1 legs SAME\n" % (legs[names[k]] == "SAME"), 0, ""
        with contextlib.redirect_stdout(io.StringIO()) as out, contextlib.redirect_stderr(io.StringIO()) as err:
            stop, res = "", None
            try:
                res = self.playthrough.cmp_many(names, one, 2)
            except SystemExit as e:
                stop = str(e.code)
        text = out.getvalue() + err.getvalue() + stop
        return res, text, self.regress.grade(self.CMP, text, 1.0)

    def test_the_longest_leg_starts_first_and_the_verdicts_keep_the_routes_order(self):
        started, size = [], [5, 90, 40]

        def one(k):
            started.append(k)
            return "leg %d\nplaythrough: 1/1 legs SAME\n" % k, 0, ""
        with contextlib.redirect_stdout(io.StringIO()) as out:
            res = self.playthrough.cmp_many(["a", "b", "c"], one, 1, size=lambda k: size[k])
        self.assertEqual((res, started, out.getvalue()), ([True] * 3, [1, 2, 0], "leg 0\nleg 1\nleg 2\n"))

    def test_a_leg_without_its_state_does_not_hide_a_different_leg(self):
        res, text, result = self.compare({"01_a": "SAME", "02_b": None, "03_c": "DIFFERENT"})
        self.assertEqual(res, [True, False, False])
        self.assertIn("playthrough: NOT GRADED 02_b -- route state saves/playthrough/02_b.state does not exist\n", text)
        self.assertIn("playthrough: 03_c DIFFERENT", text)
        self.assertEqual(result["status"], "FAIL")

    def test_a_leg_without_its_state_fails_a_check_whose_others_are_same(self):
        res, _, result = self.compare({"01_a": "SAME", "02_b": None, "03_c": "SAME"})
        self.assertEqual((res, result["status"]), ([True, False, True], "FAIL"))

    def test_a_compare_none_of_whose_legs_has_a_state_is_a_skip(self):
        self.assertEqual(self.compare({"01_a": None, "02_b": None})[2]["status"], "SKIP")

    def play(self, start, out, rc, writes=True):
        """oracle_play with a cartridge that writes its state (or not) and ends with exit code rc."""
        def run(argv, env=None, **_):
            if writes:
                Path(env["PEEK_SAVE"]).write_bytes(b"new")
            return subprocess.CompletedProcess(argv, rc, "", "why")
        with mock.patch.object(self.playthrough.subprocess, "run", run), \
                mock.patch.object(self.playthrough, "TMP", str(self.root / "tmp")), \
                contextlib.redirect_stderr(io.StringIO()) as err:
            return self.playthrough.oracle_play(str(start), [(0, 1)], str(out)), err.getvalue()

    def test_a_failed_play_leaves_no_older_state_behind(self):
        start, out = self.states / "01_a.state", self.states / "02_b.state"
        for rc, writes in ((3, True), (3, False), (0, False)):
            start.write_bytes(b"start")
            out.write_bytes(b"old")
            ok, err = self.play(start, out, rc, writes)
            self.assertFalse(ok)
            self.assertIn("failed (exit code %d):\nwhy" % rc, err)
            self.assertEqual([p.name for p in self.states.iterdir()], ["01_a.state"])

    def test_a_play_over_its_own_start_state(self):
        start = self.states / "01_a.state"
        start.write_bytes(b"start")
        self.assertFalse(self.play(start, start, 3)[0])
        self.assertEqual(start.read_bytes(), b"start")
        self.assertTrue(self.play(start, start, 0)[0])
        self.assertEqual(start.read_bytes(), b"new")
        self.assertEqual([p.name for p in self.states.iterdir()], ["01_a.state"])

    def test_another_missing_state_is_a_failure(self):
        line = self.stop_line(self.playthrough.need_state, str(self.root / "cut.state"))
        self.assertTrue(line.endswith("cut.state does not exist"), line)
        self.assertEqual(self.regress.grade({"expect": ["never printed"]}, line, 1.0)["status"], "FAIL")

    def test_failed_peek_shows_its_output_and_never_reads_an_older_file(self):
        state = self.states / "07_merchant.state"
        state.write_bytes(b"x")
        raw = self.root / "seed.raw"
        Path(str(raw) + ".wram").write_bytes(b"an earlier run's")
        with mock.patch.object(self.playthrough, "CT", sys.executable):   # python knows no --peek: exit code 2, a usage text
            line = self.stop_line(self.playthrough.peek_wram, str(state), str(raw))
        self.assertIn("failed (exit code 2)", line)
        self.assertIn("--peek", line.split("\n", 1)[1])
        self.assertEqual(self.regress.grade({"expect": ["never printed"]}, line, 1.0)["status"], "FAIL")

    def test_power_on_needs_no_file(self):
        self.playthrough.need_state("boot")

    def test_advice_names_the_command_for_a_route_state(self):
        advice = "\n".join(self.regress.skip_advice({"saves/playthrough/07_merchant.state": 2}))
        self.assertIn("tools/playthrough.py play", advice)
        self.assertIn("07_merchant.state  (2 checks)", advice)


if __name__ == "__main__":
    unittest.main()
