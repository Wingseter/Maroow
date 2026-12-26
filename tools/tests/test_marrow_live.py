"""Commands on a project that an editor has open.

Usage: test_marrow_live.py <path to marrow> <path to marrow_live_host> [unittest options]
"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
import unittest

if os.name == "posix":
    import resource
    import signal

import test_marrow_cli
from live_host import LiveHost, StandInCommand, presence_is_held
from test_marrow_cli import SPINE_KEY, CliTestCase, rotate

HOST = ""


class LiveTestCase(CliTestCase):
    def start_host(self, project=None):
        host = LiveHost(HOST, project or self.project)
        self.addCleanup(host.close)
        return host

    def stand_in(self):
        command = StandInCommand(self.project)
        self.addCleanup(command.close)
        return command

    def edited(self, text, *arguments):
        """The project `text` after a `set_transform` made without an editor."""
        folder = self.directory / "elsewhere"
        folder.mkdir(exist_ok=True)
        for name in ("player_idle.mskl", "player_idle.matl", "player_fixture.png"):
            shutil.copyfile(self.directory / name, folder / name)
        project = folder / self.project.name
        project.write_text(text, encoding="utf-8")
        self.result("set_transform", project, *(arguments or (*SPINE_KEY, "time=0.25", "angle=40")))
        return project.read_text(encoding="utf-8")

    def file_text(self):
        return self.project.read_text(encoding="utf-8")


@unittest.skipUnless(os.name == "posix", "uses fcntl")
class EditorServesTests(LiveTestCase):
    """The editor's side of the protocol, asked by a stand-in for `marrow`."""

    LABEL = "Agent: set_transform"

    def setUp(self):
        super().setUp()
        self.host = self.start_host()
        self.command = self.stand_in()

    def commit_members(self, *arguments, focus=("idle", 0.25)):
        snapshot = self.command.request("snapshot")
        return {
            "base": snapshot["base"], "text": self.edited(snapshot["text"], *arguments),
            "label": self.LABEL, "op": "set_transform",
            "focus": {"animation": focus[0], "time": focus[1]}}

    def commit(self, *arguments, **options):
        return self.command.request("commit", **self.commit_members(*arguments, **options))

    def assert_untouched(self, before, *, file_text):
        """The host is as it was in the state `before`, whatever it says about the attempt."""
        after = self.host.state()
        for member in ("dirty", "shown_dirty", "undo_count", "undo", "redo", "animation", "time",
                       "camera", "chip"):
            self.assertEqual(after[member], before[member], member)
        self.assertEqual(self.host.text(), before["text"])
        self.assertEqual(self.file_text(), file_text)

    def state_and_text(self):
        return {**self.host.state(), "text": self.host.text()}

    def test_the_open_project_is_served(self):
        self.assertIs(self.host.started["serving"], True)
        self.assertTrue(presence_is_held(self.project))
        self.assertTrue(self.command.folder.is_dir())
        self.host.close()
        self.assertFalse(presence_is_held(self.project))

    def test_a_snapshot_is_what_the_editor_holds(self):
        snapshot = self.command.request("snapshot")
        self.assertEqual(snapshot["text"], self.host.text())
        self.assertIs(snapshot["editor"]["unsaved"], False)
        self.host.say("edit arm_l 0.1 33")
        edited = self.command.request("snapshot")
        self.assertEqual(edited["text"], self.host.text())
        self.assertNotEqual(edited["text"], snapshot["text"])
        self.assertNotEqual(edited["base"], snapshot["base"])
        self.assertIs(edited["editor"]["unsaved"], True)

    def test_a_snapshot_tells_what_the_person_looks_at(self):
        self.host.say("animation idle")
        self.host.say("seek 0.4")
        self.host.say("select bone arm_l")
        self.host.say("select key arm_l 0.25")
        self.assertEqual(self.command.request("snapshot")["editor"], {
            "unsaved": False, "save_waits": False, "last_step": None, "agents_blocked": False,
            "animation": "idle", "time": 0.4, "playing": False,
            "selection": {"bones": ["arm_l"], "slots": [], "keys": [
                {"kind": "transform", "animation": "idle", "bone": "arm_l", "channel": "rotate",
                 "time": 0.25}]}})

    def test_a_commit_into_a_saved_project_is_saved(self):
        for line in ("camera 12 34 1.5", "select bone arm_l", "input"):
            self.host.say(line)
        before = self.host.state()
        self.assertEqual(before["camera"], [12, 34, 1.5])
        original = self.file_text()
        loaded = self.host.text()
        commit = self.commit_members()
        answer = self.command.request("commit", **commit)
        self.assertIs(answer["ok"], True, answer)
        self.assertEqual(answer["editor"], {"unsaved": False})
        self.assertEqual(answer["saved"]["path"], str(self.project))
        self.assertEqual(
            Path(answer["saved"]["backup"]).read_text(encoding="utf-8"), original)
        self.assertEqual(len(self.backups()), 2)
        self.assertEqual(self.file_text(), commit["text"])
        self.assertEqual(self.host.text(), commit["text"])
        after = self.host.state()
        self.assertEqual((after["dirty"], after["shown_dirty"]), (False, False))
        self.assertEqual(after["undo_count"], before["undo_count"] + 1)
        self.assertEqual(after["undo"], self.LABEL)
        for member in ("camera", "selection", "animation", "time"):
            self.assertEqual(after[member], before[member], member)
        self.assertEqual(after["activity_count"], before["activity_count"] + 1)
        self.assertEqual(after["activity"], {
            "op": "set_transform", "ok": True, "message": after["status"],
            "animation": "idle", "time": 0.25})
        self.host.say("undo")
        self.assertEqual(self.host.text(), loaded)

    def test_a_commit_into_an_unsaved_project_stays_unsaved(self):
        original = self.file_text()
        self.host.say("edit arm_l 0.1 33")
        commit = self.commit_members()
        answer = self.command.request("commit", **commit)
        self.assertEqual(
            (answer["ok"], answer["saved"], answer["editor"]), (True, None, {"unsaved": True}))
        self.assertEqual(self.host.text(), commit["text"])
        self.assertEqual(self.file_text(), original)
        self.assertEqual(self.backups(), [])
        self.assertIs(self.host.state()["dirty"], True)

    def test_a_commit_on_an_older_state_is_refused(self):
        original = self.file_text()
        commit = self.commit_members()
        self.host.say("edit arm_l 0.1 33")
        before = self.state_and_text()
        answer = self.command.request("commit", **commit)
        self.assertEqual((answer["ok"], answer["code"]), (False, "conflict"))
        self.assert_untouched(before, file_text=original)
        self.assertEqual(self.host.state()["activity_count"], before["activity_count"])

    def test_requests_wait_for_a_drag_and_a_dialog(self):
        self.host.say("gesture begin")
        self.command.publish("snapshot")
        self.host.say("wait 20")
        self.assertTrue(self.command.pending.exists())
        self.host.say("gesture end")
        self.assertIs(self.command.answer()["ok"], True)

        commit = self.commit_members()
        self.host.say("deciding on")
        with StandInCommand(self.project) as reader:
            self.command.publish("commit", **commit)
            self.assertIs(reader.request("snapshot")["ok"], True)
        self.host.say("wait 20")
        self.assertTrue(self.command.pending.exists())
        self.host.say("deciding off")
        self.assertIs(self.command.answer()["ok"], True)

    def test_blocked_agents_can_only_read(self):
        original = self.file_text()
        self.host.say("block on")
        before = self.state_and_text()
        self.assertIs(self.command.request("snapshot")["editor"]["agents_blocked"], True)
        for answer in (self.commit(), self.command.request("save")):
            self.assertEqual((answer["ok"], answer["code"]), (False, "agents_blocked"))
        self.assert_untouched(before, file_text=original)
        self.host.say("block off")
        self.assertIs(self.commit()["ok"], True)

    def test_the_view_follows_only_when_nobody_works_there(self):
        def view_after_commit(*lines, time, animation="aim"):
            for line in (f"animation {animation}", *lines):
                self.host.say(line)
            answer = self.commit(*SPINE_KEY, f"time={time}", "angle=5", focus=("idle", time))
            self.assertIs(answer["ok"], True, answer)
            state = self.host.state()
            self.assertEqual(state["status"], f"{self.LABEL} · idle at {time:.3f}s · saved")
            return state["animation"], state["time"], state["playing"]

        self.assertEqual(view_after_commit(time=0.25), ("idle", 0.25, False))
        self.assertEqual(view_after_commit("seek 0", "input", time=0.3), ("aim", 0, False))
        self.assertEqual(view_after_commit("idle 10", time=0.35), ("idle", 0.35, False))
        self.assertEqual(
            view_after_commit("seek 0", "idle 10", "follow off", time=0.4), ("aim", 0, False))
        animation, _, playing = view_after_commit("follow on", "idle 10", "play on", time=0.45)
        self.assertEqual((animation, playing), ("aim", True))
        self.host.say("play off")

    def test_the_view_stays_while_the_person_has_unsaved_work(self):
        for line in ("edit arm_l 0.1 33", "animation aim", "seek 0", "idle 10"):
            self.host.say(line)
        answer = self.commit(*SPINE_KEY, "time=0.25", "angle=5", focus=("idle", 0.25))
        self.assertIs(answer["ok"], True, answer)
        state = self.host.state()
        self.assertEqual((state["animation"], state["time"]), ("aim", 0))
        self.assertEqual(state["status"], f"{self.LABEL} · idle at 0.250s · not saved")

    def test_a_key_far_away_does_not_stop_the_editor(self):
        self.assertIs(self.commit(*SPINE_KEY, "time=1e8", "angle=5", focus=("idle", 1e8))["ok"], True)
        self.assertEqual(self.host.state()["time"], 1e8)

    def test_playback_goes_on_or_rests_whoever_edits(self):
        for index, playing in enumerate((True, False)):
            self.host.say("play on" if playing else "play off")
            self.assertIs(self.commit(*SPINE_KEY, f"time=0.{3 + index}", "angle=5")["ok"], True)
            self.assertIs(self.host.state()["playing"], playing)
        for line in ("undo", "undo", "redo"):
            self.host.say(line)
            self.assertIs(self.host.state()["playing"], False, line)

    def test_the_time_without_input_passes(self):
        self.assertGreaterEqual(self.host.state()["seconds_since_input"], 3)
        self.host.say("input")
        time.sleep(0.33)
        seconds = self.host.state()["seconds_since_input"]
        self.assertTrue(0.2 < seconds < 3, seconds)

    def test_the_chip_says_whether_agents_get_in(self):
        self.assertEqual(self.host.state()["chip"], "AGENT · READY")
        self.host.say("block on")
        self.assertEqual(self.host.state()["chip"], "AGENT · BLOCKED")

    def test_an_edit_that_the_person_took_back_is_no_unsaved_work(self):
        started_from = self.host.text()
        self.assertIs(self.commit()["editor"]["unsaved"], False)
        with_first = self.file_text()
        self.host.say("undo")
        self.assertEqual((self.host.state()["dirty"], self.file_text()), (True, with_first))
        self.assertIs(self.command.request("snapshot")["editor"]["unsaved"], True)

        answer = self.commit(*SPINE_KEY, "time=0.3", "angle=2")
        self.assertEqual(answer["saved"]["path"], str(self.project))
        self.assertEqual(
            Path(answer["saved"]["backup"]).read_text(encoding="utf-8"), with_first)
        with_second = self.file_text()
        self.assertEqual((self.host.text(), self.host.state()["dirty"]), (with_second, False))

        self.host.say("undo")
        self.host.say("edit arm_l 0.1 33")
        self.assertIsNone(self.commit()["saved"])
        self.assertEqual(self.file_text(), with_second)

        self.host.say("undo")
        self.host.say("undo")
        self.assertEqual(self.host.text(), started_from)
        self.assertIs(self.command.request("save")["ok"], True)
        state = self.host.state()
        self.assertEqual((self.file_text(), state["dirty"], state["shown_dirty"]),
                         (started_from, False, False))
        self.assertEqual(state["reviews"], 0)

    def test_a_save_for_an_agent_forgets_nothing(self):
        for time in (0.3, 0.35):
            self.assertIsNotNone(self.commit(*SPINE_KEY, f"time={time}", "angle=2")["saved"])
        self.host.say("undo")
        self.assertIs(self.command.request("save")["ok"], True)
        self.host.say("undo")
        self.assertIsNotNone(self.commit()["saved"])

    def test_what_the_person_saved_is_not_written_over(self):
        started_from = self.host.text()
        self.assertIs(self.commit()["editor"]["unsaved"], False)
        for line in ("edit arm_l 0.1 33", "save", "undo", "undo"):
            self.host.say(line)
        self.assertEqual(self.host.text(), started_from)
        saved = self.file_text()
        self.assertIsNone(self.commit(*SPINE_KEY, "time=0.3", "angle=2")["saved"])
        self.assertEqual(self.file_text(), saved)

    def test_a_deleted_folder_comes_back(self):
        shutil.rmtree(self.project.parent / ".marrow-backups")
        self.host.wait_for(
            lambda state: state["serving"] and presence_is_held(self.project), timeout=1)
        with StandInCommand(self.project) as command:
            self.assertIs(command.request("snapshot")["ok"], True)

    def test_a_save_of_unsaved_work_waits_for_the_person(self):
        self.assertEqual(self.command.request("save")["saved"]["path"], str(self.project))
        original = self.file_text()
        self.host.say("edit arm_l 0.1 33")
        for _ in range(2):
            answer = self.command.request("save")
            self.assertEqual((answer["ok"], answer["code"]), (False, "review_required"))
            state = self.host.state()
            self.assertEqual((state["reviews"], state["dirty"]), (1, True))
            self.assertEqual(state["chip"], "AGENT · 1 TO REVIEW")
        self.assertEqual(self.file_text(), original)

    def with_redo(self):
        """A clean host whose next Redo is a second edit."""
        for line in ("edit arm_l 0.1 33", "save", "edit arm_l 0.15 34", "undo", "save"):
            self.host.say(line)
        state = self.state_and_text()
        self.assertEqual((state["dirty"], state["redo"] != ""), (False, True))
        return state

    def test_a_text_of_another_build_is_refused(self):
        before = self.with_redo()
        file_text = self.file_text()
        commit = self.commit_members()
        answer = self.command.request("commit", **{**commit, "text": commit["text"] + "\n"})
        self.assertEqual((answer["ok"], answer["code"]), (False, "version_mismatch"))
        self.assert_untouched(before, file_text=file_text)

        answer = self.command.request("commit", **{
            **commit, "text": commit["text"].replace('"arm_l"', '"arm_x"')})
        self.assertEqual((answer["ok"], answer["code"]), (False, "editor_refused"))
        self.assertIn("arm_x", answer["message"])
        self.assert_untouched(before, file_text=file_text)

    def test_an_edit_that_cannot_be_saved_is_taken_back(self):
        before = self.with_redo()
        commit = self.commit_members()
        self.project.write_text("not a project", encoding="utf-8")
        answer = self.command.request("commit", **commit)
        self.assertEqual((answer["ok"], answer["code"]), (False, "project_open_failed"))
        self.assert_untouched(before, file_text="not a project")

    def test_save_as_moves_the_home(self):
        moved = self.directory / "moved.marrow"
        self.host.say(f"saveas {moved}")
        self.host.wait_for(lambda state: state["serving"] and presence_is_held(moved))
        self.assertFalse(presence_is_held(self.project))
        self.host.say(f"open {self.project}")
        self.host.wait_for(lambda state: state["serving"] and presence_is_held(self.project))
        self.assertFalse(presence_is_held(moved))

    def test_a_second_editor_leaves_the_project_to_the_first(self):
        second = self.start_host()
        self.assertEqual(
            (second.started["serving"], second.started["reason"], second.started["chip"]),
            (False, "Another editor has this project open.", "AGENT · OFF"))
        self.host.close()
        second.wait_for(lambda state: state["serving"])


@unittest.skipUnless(os.name == "posix", "uses fcntl")
class LinkedProjectTests(LiveTestCase):
    def test_a_link_is_served_where_the_file_is(self):
        links = self.directory / "links"
        links.mkdir()
        link = links / "link.marrow"
        link.symlink_to(self.project)
        for how in ("started with it", "opened later"):
            with self.subTest(how):
                if how == "opened later":
                    other = self.directory / "other.marrow"
                    shutil.copyfile(self.project, other)
                    host = LiveHost(HOST, other)
                    host.say(f"open {link}")
                else:
                    host = LiveHost(HOST, link)
                with host:
                    host.wait_for(lambda state: state["serving"])
                    self.assertTrue(presence_is_held(self.project))
                    self.assertFalse((links / ".marrow-backups").exists())


@unittest.skipUnless(os.name == "posix", "uses fcntl")
class SameContractTests(LiveTestCase):
    """Tests of the command without an editor, repeated with the project open in one."""

    def setUp(self):
        super().setUp()
        # As marrow writes it, so that the texts can be compared.
        self.result("save", self.project, "path=written.marrow")
        (self.directory / "written.marrow").replace(self.project)
        shutil.rmtree(self.directory / ".marrow-backups")
        self.host = self.start_host()

    def tearDown(self):
        self.assertEqual(self.host.text(), self.file_text())


# Left out are the tests of `help`, those that change the project file behind the editor's back
# (an_error_in_a_one_line_project_shows_the_place, a_key_before_zero_can_go,
# a_version_written_meanwhile_is_kept) and those of a project that no editor can serve
# (project_that_does_not_open, projects_with_nothing_to_back_up_to).
for name in (
        "test_read_from_a_relative_path",
        "test_arguments_reach_the_operation",
        "test_read_bones_and_keys",
        "test_parallel_export_comparisons",
        "test_wrong_command_line",
        "test_what_is_left_to_the_person",
        "test_dry_run_writes_nothing",
        "test_edit_saves_the_project",
        "test_run_applies_all_commands_or_none",
        "test_results_of_a_long_batch_are_left_out",
        "test_keys_move_by_the_whole_delta_or_not_at_all",
        "test_printed_keys_can_be_passed_back",
        "test_unknown_arguments_are_refused",
        "test_argument_values_are_checked",
        "test_fitting_argument_values_are_accepted",
        "test_the_batch_itself_refuses_what_it_does_not_run",
        "test_preview_state_is_not_persistent",
        "test_parallel_edits_all_arrive",
        "test_save_and_export_stay_in_the_project_directory",
        "test_imports_write_nothing"):
    setattr(SameContractTests, name, getattr(test_marrow_cli.MarrowCliTests, name))


@unittest.skipUnless(os.name == "posix", "uses fcntl")
class LiveCommandTests(LiveTestCase):
    """`marrow` on a project that an editor has open."""

    LABEL = "Agent: set_transform"
    NOT_WRITTEN = "The editor holds unsaved changes, so the file was not written."

    def setUp(self):
        super().setUp()
        self.host = self.start_host()
        self.original = self.file_text()

    def edit_arguments(self, time=0.25, angle=40):
        return ("set_transform", self.project, *SPINE_KEY, f"time={time}", f"angle={angle}")

    def edit(self, *arguments, **values):
        return self.result(*self.edit_arguments(**values), *arguments)

    def refused_edit(self, code, *arguments, **values):
        return self.assert_refused(
            code, *self.edit_arguments(**values), *arguments, exit_code=1)

    def start(self, *arguments):
        process = subprocess.Popen(
            [test_marrow_cli.MARROW, *map(str, arguments)], cwd=self.directory,
            stdout=subprocess.PIPE, text=True, encoding="utf-8")
        self.addCleanup(process.stdout.close)
        self.addCleanup(process.wait)
        self.addCleanup(process.kill)
        return process

    def finished(self, process, exit_code=0):
        output = process.communicate(timeout=60)[0]
        self.assertEqual(process.returncode, exit_code, output)
        return json.loads(output)

    def messages_folder(self):
        return self.directory / ".marrow-backups" / "player_idle.marrow.live"

    def messages(self):
        """What commands have left in the editor's folder."""
        return sorted(self.messages_folder().iterdir())

    def wait_for_request(self):
        deadline = time.monotonic() + 10
        while not [path for path in self.messages() if path.name.endswith(".request.json")]:
            self.assertLess(time.monotonic(), deadline, "the command sent no request")
            time.sleep(0.005)

    def arm_keys(self):
        """The times of the rotate keys of `arm_l`, where the person at the editor works."""
        lane, = self.result(
            "timeline.keys", self.project, "animation=idle", "bone=arm_l")["scene_delta"]["lanes"]
        return [key["time"] for key in lane["keys"]]

    def test_an_edit_is_saved_when_nothing_else_is_unsaved(self):
        before = self.host.text()
        undo_count = self.host.state()["undo_count"]
        result = self.edit()
        self.assertEqual(result["editor"], {"unsaved": False})
        self.assertEqual(result["saved"]["path"], str(self.project))
        self.assertEqual(
            Path(result["saved"]["backup"]).read_text(encoding="utf-8"), self.original)
        self.assertNotIn(self.NOT_WRITTEN, result["message"])
        state = self.host.state()
        self.assertEqual((state["undo"], state["undo_count"]), (self.LABEL, undo_count + 1))
        self.assertEqual(self.host.text(), self.file_text())
        self.assertEqual(self.added_angles(), {0.25: 40})
        self.assertEqual(self.messages(), [])
        self.host.say("undo")
        self.assertEqual(self.host.text(), before)

    def test_the_editor_learns_where_the_edit_is(self):
        def seen():
            activity = self.host.state()["activity"]
            return activity["op"], activity["animation"], activity["time"]

        self.edit()
        self.assertEqual(seen(), ("set_transform", "idle", 0.25))
        self.result("animation.create", self.project, "name=nod")
        self.assertEqual(seen(), ("animation.create", "nod", None))
        # What is gone cannot be shown.
        self.result("run", self.project, self.write_commands([
            {"op": "remove_transform_keyframe", "args": {
                "animation": "idle", "bone": "spine", "channel": "rotate", "time": 0.25}},
            {"op": "animation.delete", "args": {"name": "nod"}}]))
        self.assertEqual(seen(), ("run", "", None))

    def test_a_run_is_one_step_with_its_own_label(self):
        undo_count = self.host.state()["undo_count"]
        self.result("run", self.project, self.write_commands(
            {"label": "Two keys", "commands": [rotate(1, 0.1), rotate(2, 0.2)]}))
        state = self.host.state()
        self.assertEqual((state["undo"], state["undo_count"]), ("Two keys", undo_count + 1))

    def test_an_edit_does_not_save_the_work_of_the_person(self):
        self.host.say("edit arm_l 0.1 33")
        result = self.edit()
        self.assertIsNone(result["saved"])
        self.assertEqual(result["editor"], {"unsaved": True})
        self.assertTrue(result["message"].endswith(self.NOT_WRITTEN), result["message"])
        self.assertEqual(self.file_text(), self.original)
        self.assertEqual(self.backups(), [])
        self.assertEqual(self.added_angles(), {0.25: 40})
        self.assertEqual(self.arm_keys(), [0.1, 0.25, 0.5])
        self.assertEqual(self.result("bones.list", self.project)["editor"], {"unsaved": True})

    def test_an_edit_starts_over_when_the_person_was_faster(self):
        undo_count = self.host.state()["undo_count"]
        self.host.say("on-snapshot 1 edit arm_l 0.1 33")
        self.edit()
        self.assertEqual(self.host.state()["undo_count"], undo_count + 2)
        self.assertEqual(self.added_angles(), {0.25: 40})
        self.assertEqual(self.arm_keys(), [0.1, 0.25, 0.5])

        self.host.say("on-snapshot 3 edit arm_l 0.6 34")
        self.refused_edit("project_changed_in_editor", time=0.3)
        self.assertEqual(self.added_angles(), {0.25: 40})
        self.assertEqual(self.arm_keys(), [0.1, 0.25, 0.5, 0.6, 0.61, 0.62])
        self.assertEqual(self.messages(), [])

    def test_the_person_saves_during_an_edit(self):
        self.host.say("edit arm_l 0.1 33")
        self.host.say("gesture begin")
        # Long enough for the lines below to come between the snapshot and the commit.
        command = self.start("run", self.project, self.write_commands(
            [rotate(index, index / 500) for index in range(1, 250)]))
        self.wait_for_request()
        for line in ("gesture end", "wait 2", "save"):
            self.host.say(line)
        self.assertIsNone(command.poll())
        result = self.finished(command)
        self.assertEqual(result["editor"], {"unsaved": False})
        self.assertEqual(result["saved"]["path"], str(self.project))
        self.assertEqual(self.file_text(), self.host.text())

    def test_a_busy_editor_is_waited_for(self):
        before = self.host.text()
        self.host.say("gesture begin")
        for command in (self.edit_arguments(), ("bones.list", self.project)):
            with self.subTest(command=command[0]):
                start = time.monotonic()
                self.assert_refused("editor_busy", *command, "--lock-wait", "0", exit_code=1)
                self.assertGreaterEqual(time.monotonic() - start, 2)
                self.assertEqual(self.messages(), [])
        waiting = self.start(*self.edit_arguments(time=0.3))
        self.wait_for_request()
        self.assertIsNone(waiting.poll())
        self.host.say("gesture end")
        self.finished(waiting)
        self.assertEqual(self.added_angles(), {0.3: 40}, "an edit that was given up arrived")
        self.host.say("undo")
        self.assertEqual(self.host.text(), before)

    def test_blocked_agents_read_and_check_only(self):
        self.host.say("block on")
        before = self.tree()
        self.refused_edit("agents_blocked")
        for command in ("save",), ("save", "path=copy.marrow"), ("export_runtime",):
            with self.subTest(command=command):
                self.assert_refused(
                    "agents_blocked", command[0], self.project, *command[1:], exit_code=1)
        self.assertEqual(self.added_angles(), {})
        self.edit("--dry-run")
        after = self.tree()
        after.pop(self.directory / ".marrow-backups" / "player_idle.marrow.lock")
        self.assertEqual(after, before)

    def test_save(self):
        result = self.result("save", self.project)
        self.assertEqual(result["scene_delta"]["path"], str(self.project))
        self.assertEqual(result["editor"], {"unsaved": False})
        self.assertEqual(self.file_text(), self.host.text())
        saved = self.file_text()

        self.host.say("edit arm_l 0.1 33")
        for path in ((), ("path=player_idle.marrow",)):
            self.assert_refused("review_required", "save", self.project, *path, exit_code=1)
            self.assertEqual(self.host.state()["reviews"], 1)
        self.assertEqual(self.file_text(), saved)
        self.assertEqual(self.waiting(), (True, True))
        self.host.say("reject")
        self.assertEqual(self.waiting(), (True, False))
        self.assert_refused("review_required", "save", self.project, exit_code=1)
        self.edit()
        self.host.say("save")
        self.assertEqual(self.waiting(), (False, False))
        self.assertEqual(self.file_text(), self.host.text())

        self.host.say("edit arm_l 0.1 34")
        result = self.result("save", self.project, "path=copy.marrow")
        self.assertEqual(result["editor"], {"unsaved": True})
        self.assertEqual(
            (self.directory / "copy.marrow").read_text(encoding="utf-8"), self.host.text())

    def waiting(self):
        """Whether the editor holds unsaved changes, and whether a save waits for approval."""
        described = self.result("editor.describe", self.project)["scene_delta"]
        return described["unsaved"], described["save_waits"]

    def test_what_the_person_looks_at(self):
        for line in ("animation idle", "seek 0.4", "select bone arm_l", "select key arm_l 0.25",
                     "edit arm_l 0.1 33"):
            self.host.say(line)
        result = self.result("editor.describe", self.project)
        self.assertNotIn("editor", result)
        described = result["scene_delta"]
        key, = described["selection"].pop("keys")
        self.assertEqual(described, {
            "open": True, "unsaved": True, "save_waits": False, "last_step": self.host.state()["undo"],
            "agents_blocked": False, "animation": "idle", "time": 0.4, "playing": False,
            "selection": {"bones": ["arm_l"], "slots": []}})
        moved = self.result("timeline.retime_keyframes", self.project, "delta=0.05",
                            "keys=" + json.dumps([key]), "--dry-run")
        self.assertEqual(moved["scene_delta"]["changes"]["key_count"], 2)
        self.host.close()
        self.assertEqual(
            self.result("editor.describe", self.project)["scene_delta"], {"open": False})

    def test_every_read_says_that_changes_are_unsaved(self):
        def reported():
            described = self.result("scene.describe", self.project)
            diagnosed = self.result("project.diagnostics", self.project)
            codes = [issue["code"] for issue in diagnosed["scene_delta"]["issues"]]
            return {
                described["editor"]["unsaved"], described["scene_delta"]["project_dirty"],
                diagnosed["editor"]["unsaved"], diagnosed["scene_delta"]["project_dirty"],
                "project.unsaved_changes" in codes}

        self.assertEqual(reported(), {False})
        self.host.say("edit arm_l 0.1 33")
        self.assertEqual(reported(), {True})
        self.host.say("save")
        self.assertEqual(reported(), {False})

    def test_two_agents_share_one_undo(self):
        self.edit(time=0.2, angle=1)
        self.edit(time=0.3, angle=2)
        shown, = self.result(
            "undo", self.project, "--dry-run")["scene_delta"]["changes"]["keys"]
        self.assertEqual((shown["time"], shown["after"]), (0.3, None))
        taken_back, = self.undo()["scene_delta"]["changes"]["keys"]
        self.assertEqual(taken_back, shown)
        self.assertEqual(self.added_angles(), {0.2: 1})

    def test_the_editor_dies_before_it_has_the_edit(self):
        self.host.say("crash snapshot claimed")
        result = self.edit()
        self.assertNotIn("editor", result)
        self.assertTrue(Path(result["saved"]["backup"]).is_file())
        self.assertEqual(self.added_angles(), {0.25: 40})
        self.assertEqual(self.messages(), [])

        self.host = self.start_host()
        self.host.say("gesture begin")
        waiting = self.start(*self.edit_arguments(time=0.3))
        self.wait_for_request()
        self.host.kill()
        self.assertNotIn("editor", self.finished(waiting))
        self.assertEqual(self.added_angles(), {0.25: 40, 0.3: 40})
        self.assertEqual(self.messages(), [])

    def test_the_editor_dies_with_the_edit(self):
        for point in ("claimed", "adopted"):
            with self.subTest(point=point):
                self.host.say(f"crash commit {point}")
                refused = self.refused_edit("editor_closed")
                self.assertIn("Read the project again", refused["message"])
                self.assertEqual(self.file_text(), self.original)
                self.assertEqual(self.messages(), [])
                self.host = self.start_host()
        for angle, point in enumerate(("saved", "handled"), start=1):
            with self.subTest(point=point):
                self.host.say(f"crash commit {point}")
                result = self.edit(angle=angle)
                self.assertEqual(
                    result["saved"], {"path": str(self.project), "backup": None})
                self.assertIn("could not confirm it", result["message"])
                self.assertEqual(self.added_angles(), {0.25: angle})
                self.host = self.start_host()
        # An edit the editor saved with its last breath can be taken back like any other.
        self.undo()
        self.assertEqual(self.added_angles(), {0.25: 1})

    def test_a_killed_command_leaves_no_edit(self):
        before = self.host.text()
        self.host.say("gesture begin")
        command = self.start(*self.edit_arguments())
        self.wait_for_request()
        command.kill()
        command.wait()
        self.host.say("gesture end")
        self.host.say("wait 5")
        self.assertEqual(self.host.text(), before)
        self.assertEqual(self.messages(), [])

    def test_parallel_edits_are_one_undo_step_each(self):
        undo_count = self.host.state()["undo_count"]
        angles = {0.1: 1, 0.2: 2, 0.3: 3, 0.4: 4, 0.6: 5, 0.7: 6, 0.8: 7, 0.9: 8}
        for process in [self.start(*self.edit_arguments(time=time_, angle=angle))
                        for time_, angle in angles.items()]:
            self.finished(process)
        self.assertEqual(self.added_angles(), angles)
        self.assertEqual(self.host.text(), self.file_text())
        self.assertEqual(self.host.state()["undo_count"], undo_count + 8)

    def test_an_editor_out_of_reach_is_not_gone_around(self):
        def limit():
            signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
            resource.setrlimit(resource.RLIMIT_FSIZE, (10, 10))
        self.assert_refused("lock_failed", *self.edit_arguments(), exit_code=1, preexec_fn=limit)
        self.assertEqual(self.messages(), [])
        if os.geteuid() != 0:
            folder = self.directory / ".marrow-backups" / "player_idle.marrow.live"
            self.addCleanup(folder.chmod, 0o755)
            folder.chmod(0o555)
            self.refused_edit("lock_failed")
            self.assert_refused("lock_failed", "bones.list", self.project, exit_code=1)
        self.assertEqual(self.file_text(), self.original)

    def test_from_a_sandbox(self):
        profile = (
            '(version 1)(deny default)(allow process*)(allow sysctl-read)(allow mach-lookup)'
            f'(allow file-read*)(allow file-write* (subpath "{self.directory}"))'
            '(allow file-write* (literal "/dev/null"))(deny network*)')
        sandbox = [shutil.which("sandbox-exec") or "", "-p", profile]
        if not sandbox[0] or subprocess.run(
                [*sandbox, "/usr/bin/true"], capture_output=True).returncode != 0:
            self.skipTest("no sandbox-exec here")

        def sandboxed(*arguments):
            completed = subprocess.run(
                [*sandbox, test_marrow_cli.MARROW, *map(str, arguments)], timeout=60,
                capture_output=True, text=True, encoding="utf-8")
            self.assertEqual((completed.returncode, completed.stderr), (0, ""), completed.stdout)
            return json.loads(completed.stdout)

        self.host.say("edit arm_l 0.1 33")
        self.assertEqual(sandboxed("bones.list", self.project)["editor"], {"unsaved": True})
        self.assertEqual(sandboxed(*self.edit_arguments())["editor"], {"unsaved": True})
        self.assertEqual(self.host.state()["undo"], self.LABEL)

    def test_a_picture_shows_unsaved_work(self):
        def draw(name):
            result = self.render_if_possible(
                self.project, "animation=idle", "times=[0.25]", "frame=[15,60,200]",
                f"out={self.directory / name}")
            return result and Path(result["images"][0]["path"]).read_bytes()

        before = draw("before")
        if before is None:
            self.skipTest("nothing can be drawn here")
        self.host.say("edit spine 0.25 40")
        self.assertNotEqual(draw("after"), before)
        self.assertEqual(self.file_text(), self.original)

    def test_an_edit_after_the_person_took_one_back(self):
        self.edit()
        self.host.say("undo")
        self.assertIs(
            self.result("editor.describe", self.project)["scene_delta"]["unsaved"], True)
        result = self.edit(angle=45)
        self.assertTrue(Path(result["saved"]["backup"]).is_file())
        self.assertEqual(result["editor"], {"unsaved": False})
        self.assertEqual(self.file_text(), self.host.text())
        self.assertEqual(self.added_angles(), {0.25: 45})

        self.host.say("undo")
        self.result("save", self.project)
        self.assertEqual(self.file_text(), self.host.text())
        self.assertEqual(self.added_angles(), {})

    def undo(self):
        """Runs `marrow undo` and checks that it is one more step for the person."""
        before = self.host.state()
        result = self.result("undo", self.project)
        after = self.host.state()
        self.assertEqual(
            (after["undo_count"], after["undo"]), (before["undo_count"] + 1, "Agent: undo"))
        return result

    def nothing_to_undo(self):
        text, file_text = self.host.text(), self.file_text()
        self.assert_refused("nothing_to_undo", "undo", self.project, exit_code=1)
        self.assertEqual((self.host.text(), self.file_text()), (text, file_text))

    def test_undo_in_the_editor(self):
        texts = [self.host.text()]
        for angle in (1, 2):
            self.edit(angle=angle)
            texts.append(self.host.text())
        for text in (texts[1], texts[0]):
            result = self.undo()
            self.assertTrue(Path(result["saved"]["backup"]).is_file())
            self.assertEqual(result["editor"], {"unsaved": False})
            self.assertEqual((self.host.text(), self.file_text()), (text, text))
        self.assertEqual(self.host.state()["activity"]["op"], "undo")
        self.nothing_to_undo()
        # The person can undo that as well.
        self.host.say("undo")
        self.assertEqual(self.host.text(), texts[1])

    def test_undo_spares_what_the_person_did(self):
        before = self.host.text()
        self.edit()
        self.host.say("edit arm_l 0.1 33")
        self.nothing_to_undo()
        self.host.say("undo")
        self.undo()
        self.assertEqual(self.host.text(), before)

        self.edit()
        self.host.say("undo")
        self.nothing_to_undo()
        self.host.say("redo")
        self.undo()
        self.assertEqual(self.host.text(), before)

    def test_undo_after_the_person_took_an_edit_back(self):
        before = self.host.text()
        self.edit(angle=1)
        first = self.host.text()
        self.edit(angle=2)
        self.host.say("undo")
        self.edit(angle=3)
        for text in (first, before):
            self.undo()
            self.assertEqual(self.host.text(), text)
        self.nothing_to_undo()

    def test_undo_of_an_edit_that_was_not_saved(self):
        self.host.say("edit arm_l 0.1 33")
        before = self.host.text()
        self.assertIsNone(self.edit()["saved"])
        result = self.undo()
        self.assertEqual((result["saved"], result["editor"]), (None, {"unsaved": True}))
        self.assertTrue(result["message"].endswith(self.NOT_WRITTEN), result["message"])
        self.assertEqual(self.host.text(), before)
        self.assertEqual(self.file_text(), self.original)

    def test_undo_on_the_other_route(self):
        self.edit()
        self.host.close()
        self.assertNotIn("editor", self.result("undo", self.project))
        self.assertEqual(self.added_angles(), {})
        self.edit()
        self.host = self.start_host()
        self.undo()
        self.assertEqual(self.added_angles(), {})

    def test_an_edit_that_was_lost_does_not_hide_the_one_before(self):
        self.edit()
        self.host.say("crash commit claimed")
        self.refused_edit("editor_closed", angle=45)
        self.result("undo", self.project)
        self.assertEqual(self.added_angles(), {})

    def test_undo_when_agents_are_blocked(self):
        self.edit()
        self.host.say("block on")
        self.assert_refused("agents_blocked", "undo", self.project, exit_code=1)
        self.result("undo", self.project, "--dry-run")
        self.assertEqual(self.added_angles(), {0.25: 40})

    def test_undo_starts_over_when_the_person_was_faster(self):
        self.edit()
        self.host.say("on-snapshot 1 edit arm_l 0.1 33")
        self.assert_refused("nothing_to_undo", "undo", self.project, exit_code=1)
        self.assertEqual(self.added_angles(), {0.25: 40})
        self.assertIn(0.1, self.arm_keys())
        self.host.say("undo")
        self.undo()

    def test_an_edit_that_came_back_has_its_name(self):
        def last_step():
            return self.result("editor.describe", self.project)["scene_delta"]["last_step"]
        self.assertIsNone(last_step())
        self.edit()
        self.assertEqual(last_step(), self.LABEL)
        self.undo()
        self.assertEqual(last_step(), "Agent: undo")
        self.host.say("undo")
        self.assertEqual(last_step(), self.LABEL)
        self.assert_refused("nothing_to_undo", "undo", self.project, exit_code=1)

    def test_a_person_and_an_agent_on_one_project(self):
        self.host.say("edit arm_l 0.1 33")
        self.assertEqual(self.file_text(), self.original)
        self.assertIn(0.1, self.arm_keys())
        described = self.result("editor.describe", self.project)["scene_delta"]
        self.assertEqual((described["open"], described["unsaved"]), (True, True))
        result = self.edit()
        self.assertEqual((result["saved"], result["editor"]), (None, {"unsaved": True}))
        self.assertEqual(self.host.state()["undo"], self.LABEL)
        self.assertEqual(self.file_text(), self.original)

        self.host.say("save")
        described = self.result("editor.describe", self.project)["scene_delta"]
        self.assertIs(described["unsaved"], False)
        both = self.file_text()
        self.assertEqual(self.host.text(), both)
        backup = self.edit(angle=45)["saved"]["backup"]
        self.assertEqual(Path(backup).read_text(encoding="utf-8"), both)
        saved = self.file_text()
        self.host.say("undo")
        self.assertEqual(self.host.text(), both)
        self.assertIs(self.host.state()["dirty"], True)
        self.assertEqual(self.file_text(), saved)

        result = self.edit(angle=47)
        self.assertTrue(Path(result["saved"]["backup"]).is_file())
        self.assertEqual(result["editor"], {"unsaved": False})
        self.assertEqual(self.added_angles(), {0.25: 47})
        self.undo()
        self.assertEqual((self.host.text(), self.file_text()), (both, both))
        self.undo()
        self.assertEqual(self.host.text(), self.file_text())
        self.assertEqual(self.added_angles(), {})
        self.assertIn(0.1, self.arm_keys())
        self.nothing_to_undo()

        self.host.close()
        self.assertIn(0.1, self.arm_keys())
        self.assertNotIn("editor", self.edit(angle=50))
        self.assertEqual(self.added_angles(), {0.25: 50})
        self.assertEqual(self.messages(), [])

    def test_deleted_lock_files_cut_nobody_off(self):
        self.host.say("edit arm_l 0.1 33")
        for path in (self.directory / ".marrow-backups").rglob("*.lock"):
            path.unlink()
        self.host.wait_for(lambda state: presence_is_held(self.project), timeout=2)
        self.assertIn(0.1, self.arm_keys())
        self.assertEqual(self.edit()["editor"], {"unsaved": True})
        state = self.host.state()
        self.assertEqual((state["undo"], state["disk_prompt"]), (self.LABEL, False))
        self.assertIs(self.start_host().state()["serving"], False)

    def test_keep_mine_writes_nothing_behind_a_linked_backup_directory(self):
        self.host.say("edit arm_l 0.1 33")
        mine = self.host.text()
        elsewhere = self.directory / "elsewhere"
        elsewhere.mkdir()
        (self.directory / ".marrow-backups").rename(self.directory / "old")
        (self.directory / ".marrow-backups").symlink_to(elsewhere)
        new = self.directory / "new"
        new.write_text(self.original.replace('"angle": 8', '"angle": 77'), encoding="utf-8")
        new.rename(self.project)
        self.host.wait_for(lambda state: state["disk_prompt"])
        with self.assertRaisesRegex(AssertionError, "refused"):
            self.host.say("disk keep")
        self.assertIs(self.host.state()["disk_prompt"], True)
        self.assertEqual(self.host.text(), mine)
        self.assertEqual(list(elsewhere.iterdir()), [])

    def test_an_edit_that_cannot_be_withdrawn(self):
        self.edit()
        before, folder = self.host.text(), self.messages_folder()
        self.host.say("gesture begin")
        waiting = self.start(*self.edit_arguments(angle=45), "--lock-wait", "0")
        self.wait_for_request()
        folder.chmod(0o555)
        self.addCleanup(folder.chmod, 0o755)
        started = time.monotonic()
        refused = self.finished(waiting, exit_code=1)
        self.assertLess(time.monotonic() - started, 20)
        self.assertEqual(refused["error"]["code"], "lock_failed", refused)
        self.assertIn("Nothing was done", refused["message"])

        folder.chmod(0o755)
        self.host.say("gesture end")
        self.host.say("wait 5")
        self.assertEqual(self.host.text(), before)
        self.assertEqual(self.messages(), [])
        self.edit(angle=45)

    def test_undo_when_a_save_writes_the_asset_paths_differently(self):
        self.host.close()
        self.project.write_text(
            self.original.replace('"player_idle.m', '"./player_idle.m'), encoding="utf-8")
        self.host = self.start_host()
        self.edit(angle=1)
        self.edit(angle=2)
        self.undo()
        self.undo()
        self.assertEqual(self.added_angles(), {})
        self.nothing_to_undo()

        # The person's own save is no change to the project either.
        self.host.close()
        self.project.write_text(
            self.original.replace('"player_idle.m', '"./player_idle.m'), encoding="utf-8")
        self.host = self.start_host()
        self.host.say("edit arm_l 0.1 33")
        self.assertIsNone(self.edit()["saved"])
        self.host.say("save")
        self.undo()
        self.assertEqual(self.added_angles(), {})
        self.assertIn(0.1, self.arm_keys())

    def test_a_project_file_that_cannot_be_opened(self):
        broken = {
            "a conflict": self.original.replace(
                '"angle": 8', '<<<<<<< HEAD\n"angle": 8\n=======\n"angle": 77\n>>>>>>> theirs'),
            "no rig": self.original.replace('"player_idle.mskl"', '"missing.mskl"')}
        for name, text in broken.items():
            with self.subTest(file=name):
                self.assertNotEqual(text, self.original)
                self.project.write_text(text, encoding="utf-8")
                for command in self.edit_arguments(), ("save", self.project):
                    refused = self.assert_refused("project_open_failed", *command, exit_code=1)
                    self.assertIn("until a person repairs it", refused["message"])
                    self.assertRegex(refused["message"], r"missing\.mskl|\.marrow:\d+:\d+: ")
                self.assertEqual(self.file_text(), text)
                self.assertEqual(self.added_angles(), {}, "reads show the editor's version")
        self.project.write_text(self.original, encoding="utf-8")
        self.edit()
        self.assertEqual(self.added_angles(), {0.25: 40})


def main():
    global HOST
    test_marrow_cli.MARROW = str(Path(sys.argv.pop(1)).resolve())
    HOST = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()


if __name__ == "__main__":
    main()
