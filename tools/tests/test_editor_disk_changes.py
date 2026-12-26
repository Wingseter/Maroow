"""Another program changes the project file while an editor has it open.

Usage: test_editor_disk_changes.py <path to marrow> <path to marrow_live_host> [unittest options]
"""
import json
import os
import shutil
import subprocess
import unittest

import test_marrow_live
from test_marrow_live import LiveTestCase

OUTSIDE = "Changes from outside the editor"


@unittest.skipUnless(os.name == "posix", "uses fcntl")
class DiskChangeTests(LiveTestCase):
    def setUp(self):
        super().setUp()
        self.host = self.start_host()
        for line in ("camera 12 34 1.5", "animation idle", "seek 0.4"):
            self.host.say(line)
        self.loaded = self.host.text()

    def replace_file(self, text):
        """As git and most programs write: a new file takes the place of the old one."""
        new = self.directory / "new"
        new.write_text(text, encoding="utf-8")
        new.replace(self.project)

    def settled_state(self):
        """Everything in the state but the clock."""
        state = self.host.state()
        del state["seconds_since_input"]
        return state

    def assert_same_view(self, before):
        after = self.host.state()
        for member in ("camera", "animation", "time", "playing"):
            self.assertEqual(after[member], before[member], member)

    def test_an_unchanged_file_is_left_alone(self):
        before = self.settled_state()
        self.host.say("wait 250")
        self.assertEqual(self.settled_state(), before)
        self.assertEqual(before["undo_count"], 0)

    def test_a_saved_project_takes_the_change_as_one_undo_step(self):
        before = self.host.state()
        changed = self.edited(self.loaded)
        self.replace_file(changed)
        after = self.host.wait_for(lambda state: state["undo_count"] == 1, timeout=1)
        self.assertEqual(self.host.text(), changed)
        self.assertEqual((after["undo"], after["dirty"]), (OUTSIDE, False))
        self.assertIn("undo goes back", after["status"])
        self.assert_same_view(before)
        self.host.say("undo")
        self.assertEqual(self.host.text(), self.loaded)
        self.assertIs(self.host.state()["dirty"], True)
        self.host.say("wait 100")
        self.assertIs(self.host.state()["disk_prompt"], False, "asked about a known version")

    def test_another_way_to_write_the_same_project_is_no_change(self):
        before = self.settled_state()
        self.replace_file(json.dumps(json.loads(self.loaded)))
        self.host.say("wait 100")
        self.assertEqual(self.settled_state(), before)
        self.host.say("edit arm_l 0.1 33")
        self.host.say("save")
        self.assertEqual(self.file_text(), self.host.text())

    def with_unsaved_edit_and_changed_file(self):
        self.host.say("edit arm_l 0.1 33")
        mine = self.host.text()
        theirs = self.edited(self.loaded)
        self.replace_file(theirs)
        self.host.wait_for(lambda state: state["disk_prompt"], timeout=1)
        self.assertEqual(self.host.text(), mine)
        return mine, theirs

    def test_unsaved_work_is_asked_about_and_the_file_loaded(self):
        command = self.stand_in()
        mine, theirs = self.with_unsaved_edit_and_changed_file()
        snapshot = command.request("snapshot")
        self.assertEqual(snapshot["text"], mine)
        command.publish("commit", base=snapshot["base"], text=self.edited(mine), label="Agent")
        self.assertIsNone(command.answer(timeout=0.3))
        self.assertEqual(self.host.text(), mine)

        self.host.say("disk load")
        self.assertEqual(command.answer()["code"], "conflict")
        self.assertEqual(self.host.text(), theirs)
        state = self.host.state()
        self.assertEqual(
            (state["undo"], state["dirty"], state["disk_prompt"]), (OUTSIDE, False, False))
        # The undo history ends with the editor.
        self.assertEqual([path.read_text(encoding="utf-8") for path in self.backups()], [mine])
        self.host.say("undo")
        self.assertEqual(self.host.text(), mine)

    def test_the_file_is_loaded_although_no_backup_can_be_written(self):
        mine, theirs = self.with_unsaved_edit_and_changed_file()
        folder = self.directory / ".marrow-backups"
        self.addCleanup(folder.chmod, folder.stat().st_mode)
        folder.chmod(0o500)
        self.host.say("disk load")
        self.assertEqual(self.host.text(), theirs)
        self.assertIn(
            "undo goes back. Backing up the unsaved version failed", self.host.state()["status"])
        self.host.say("undo")
        self.assertEqual(self.host.text(), mine)

    def test_unsaved_work_is_kept_and_the_file_backed_up(self):
        mine, theirs = self.with_unsaved_edit_and_changed_file()
        self.host.say("disk keep")
        self.assertEqual(self.host.text(), mine)
        state = self.host.state()
        self.assertEqual((state["dirty"], state["disk_prompt"]), (True, False))
        self.assertEqual([path.read_text(encoding="utf-8") for path in self.backups()], [theirs])
        self.host.say("wait 100")
        self.assertIs(self.host.state()["disk_prompt"], False, "asked twice")
        self.assertEqual(self.file_text(), theirs)
        self.host.say("save")
        self.assertEqual(self.file_text(), mine)

    def test_a_file_that_cannot_be_loaded_leaves_the_question_open(self):
        mine, theirs = self.with_unsaved_edit_and_changed_file()
        self.replace_file("{")
        with self.assertRaisesRegex(AssertionError, "refused"):
            self.host.say("disk load")
        self.assertEqual(self.host.text(), mine)
        self.replace_file(theirs)
        self.host.say("disk load")
        self.assertEqual(self.host.text(), theirs)

    def test_save_does_not_replace_an_unseen_version(self):
        theirs = self.edited(self.loaded)
        new = self.directory / "new"
        for angle, save in enumerate(("save-after-replacing", "save as itself")):
            with self.subTest(save):
                self.host.say(f"edit arm_l 0.1 {angle}")
                new.write_text(theirs, encoding="utf-8")
                if save == "save-after-replacing":
                    self.assertIs(self.host.say(f"save-after-replacing {new}")["saved"], False)
                else:
                    self.host.say("deciding on")
                    new.replace(self.project)
                    with self.assertRaisesRegex(AssertionError, "refused"):
                        self.host.say(f"saveas {self.project}")
                    self.host.say("deciding off")
                self.assertEqual(self.file_text(), theirs)
                state = self.host.state()
                self.assertEqual((state["disk_prompt"], state["dirty"]), (True, True))
                self.host.say("disk keep")
                self.host.say("save")

    @unittest.skipIf(os.name != "posix" or os.geteuid() == 0, "root reads everything")
    def test_save_does_not_replace_a_file_that_cannot_be_read(self):
        self.host.say("edit arm_l 0.1 33")
        theirs = self.edited(self.loaded)
        self.replace_file(theirs)
        self.project.chmod(0)
        with self.assertRaisesRegex(AssertionError, "refused"):
            self.host.say("save")
        state = self.host.state()
        self.assertIn("the file on disk cannot be read", state["status"])
        self.assertIn(str(self.project), state["error"])
        self.assertIs(state["dirty"], True)
        self.project.chmod(0o644)
        self.assertEqual(self.file_text(), theirs)

    def new_project(self, name):
        target = self.directory / name
        self.host.say(
            f"new {target} {self.directory / 'player_idle.mskl'} "
            f"{self.directory / 'player_idle.matl'}")
        self.host.say("edit arm_l 0.1 33")
        return target, self.host.text()

    def save_is_asked_about(self, target):
        theirs = target.read_text(encoding="utf-8")
        with self.assertRaisesRegex(AssertionError, "refused"):
            self.host.say("save")
        self.assertIs(self.host.state()["disk_prompt"], True)
        self.assertEqual(target.read_text(encoding="utf-8"), theirs)

    def test_a_new_project_does_not_replace_a_file_that_appeared(self):
        theirs = self.edited(self.loaded)
        for choice in ("keep", "load"):
            with self.subTest(choice):
                target, mine = self.new_project(f"{choice}.marrow")
                target.write_text(theirs, encoding="utf-8")
                self.save_is_asked_about(target)
                self.host.say(f"disk {choice}")
                self.host.say("wait 100")
                state = self.host.state()
                self.assertEqual(
                    (state["disk_prompt"], state["dirty"], state["serving"]),
                    (False, choice == "keep", True))
                self.assertEqual(self.host.text(), mine if choice == "keep" else theirs)
                if choice == "keep":
                    self.assertEqual(
                        [path.read_text(encoding="utf-8") for path in self.backups()], [theirs])
                self.host.say("save")
                self.assertEqual(target.read_text(encoding="utf-8"), self.host.text())

    def test_a_new_project_replaces_the_version_it_was_made_over(self):
        first = self.directory / "first.marrow"
        second = self.directory / "second.marrow"
        for target in (first, second):
            target.write_text(self.loaded, encoding="utf-8")
        _, mine = self.new_project(first.name)
        self.host.say("save")
        self.assertEqual(first.read_text(encoding="utf-8"), mine)

        self.new_project(second.name)
        second.write_text(self.edited(self.loaded), encoding="utf-8")
        self.save_is_asked_about(second)

    def test_quit_with_a_changed_file_does_not_lose_the_persons_version(self):
        def quit_then_save():
            self.host.say("edit arm_l 0.1 33")
            self.host.say("leave")
            self.replace_file(self.edited(self.loaded))
            self.host.say("unsaved save")

        def close_the_window_behind_the_question():
            self.with_unsaved_edit_and_changed_file()
            self.host.say("leave")

        for ask in (quit_then_save, close_the_window_behind_the_question):
            with self.subTest(ask.__name__):
                ask()
                self.host.say("wait 5")
                mine = self.host.text()
                state = self.host.state()
                self.assertEqual(
                    (state["disk_prompt"], state["unsaved_prompt"], state["exits"]),
                    (True, True, False))
                self.host.say("disk load")
                self.host.say("wait 5")
                state = self.host.state()
                self.assertEqual(
                    (state["dirty"], state["unsaved_prompt"], state["exits"]),
                    (False, False, False))
                self.host.say("undo")
                self.assertEqual(self.host.text(), mine)

                self.replace_file(self.loaded)
                self.host.wait_for(lambda state: state["disk_prompt"], timeout=1)
                self.host.say("disk load")

        self.host.say("leave")
        self.assertIs(self.host.state()["exits"], True)

    def test_quit_goes_on_when_the_person_keeps_their_version(self):
        self.host.say("edit arm_l 0.1 33")
        mine = self.host.text()
        self.host.say("leave")
        self.replace_file(self.edited(self.loaded))
        self.host.say("unsaved save")
        self.host.say("disk keep")
        self.host.say("wait 5")
        state = self.host.state()
        self.assertEqual((state["unsaved_prompt"], state["exits"]), (True, False))
        self.host.say("unsaved save")
        self.assertIs(self.host.state()["exits"], True)
        self.assertEqual(self.file_text(), mine)

    def test_only_an_answer_ends_the_question_about_unsaved_work(self):
        self.host.say("edit arm_l 0.1 33")
        self.host.say("leave")
        self.host.say("undo")
        self.host.say("wait 5")
        state = self.host.state()
        self.assertEqual(
            (state["dirty"], state["unsaved_prompt"], state["exits"]), (False, True, False))

    def add_bone(self, name):
        """The rig with another bone, written the way another program does."""
        path = self.directory / "player_idle.mskl"
        rig = json.loads(path.read_text(encoding="utf-8"))
        rig["bones"].append({"name": name, "parent": "root"})
        new = self.directory / "new.mskl"
        new.write_text(json.dumps(rig), encoding="utf-8")
        new.replace(path)

    def test_a_changed_rig_is_there_for_the_next_command(self):
        # No frame is drawn here, as in a minimized editor.
        for name in ("tail", "tip"):
            self.add_bone(name)
            result = self.result(
                "set_transform", self.project, "animation=idle", f"bone={name}",
                "channel=rotate", "time=0.25", "angle=5")
            self.assertEqual(result["editor"], {"unsaved": False})

    def test_a_changed_rig_waits_for_a_drag(self):
        self.host.say("gesture begin")
        self.add_bone("tail")
        self.host.say("wait 100")
        self.assertNotIn("Hot-reloaded", self.host.state()["status"])
        self.host.say("gesture end")
        self.host.wait_for(lambda state: "Hot-reloaded" in state["status"], timeout=1)

    def test_the_persons_save_answers_a_waiting_one(self):
        self.host.say("edit arm_l 0.1 33")
        self.assertEqual(self.stand_in().request("save")["code"], "review_required")
        self.assertEqual(self.host.state()["chip"], "AGENT · 1 TO REVIEW")
        self.host.say("save")
        state = self.host.state()
        self.assertEqual((state["reviews"], state["chip"]), (0, "AGENT · READY"))
        self.assertEqual(self.file_text(), self.host.text())

    def test_a_half_written_file_is_not_taken(self):
        before = self.host.state()
        changed = self.edited(self.loaded)
        with open(self.project, "w", encoding="utf-8") as file:
            file.write(changed[:len(changed) // 2])
            file.flush()
            self.host.say("wait 250")
            half = self.host.state()
            self.assertEqual(self.host.text(), self.loaded)
            self.assertEqual(
                (half["undo_count"], half["dirty"], half["disk_prompt"]), (0, False, False))
            self.assertIn("cannot be read", half["status"])
            file.write(changed[len(changed) // 2:])
        self.host.wait_for(lambda state: state["undo_count"] == 1, timeout=1)
        self.assertEqual(self.host.text(), changed)
        self.assert_same_view(before)

    def test_a_file_that_names_another_rig_is_reloaded(self):
        shutil.copyfile(self.directory / "player_idle.mskl", self.directory / "other.mskl")
        theirs = self.loaded.replace('"player_idle.mskl"', '"other.mskl"')
        self.assertNotEqual(theirs, self.loaded)
        self.replace_file(theirs)
        state = self.host.wait_for(lambda state: "Reloaded" in state["status"], timeout=1)
        self.assertEqual(self.host.text(), theirs)
        self.assertEqual((state["undo_count"], state["dirty"]), (0, False))
        self.assertNotIn(".marrow-backups", state["status"])

        # The unsaved work that a reload discards is not one undo away.
        self.host.say("edit arm_l 0.1 33")
        mine = self.host.text()
        self.replace_file(self.loaded)
        self.host.wait_for(lambda state: state["disk_prompt"], timeout=1)
        self.host.say("disk load")
        self.assertEqual(self.host.text(), self.loaded)
        self.assertIn("your unsaved version is in .marrow-backups", self.host.state()["status"])
        self.assertEqual([path.read_text(encoding="utf-8") for path in self.backups()], [mine])

    def test_a_changed_rig_under_another_spelling_is_loaded(self):
        # What a save of `marrow` makes of a path that leads through a link.
        rig = self.directory / "player_idle.mskl"
        (self.directory / "shared").mkdir()
        rig.rename(self.directory / "shared" / rig.name)
        rig.symlink_to(f"shared/{rig.name}")
        self.host.say("reload")

        text = json.loads((self.directory / "shared" / rig.name).read_text(encoding="utf-8"))
        text["bones"].append({"name": "tail", "parent": "root"})
        new = self.directory / "new.mskl"
        new.write_text(json.dumps(text), encoding="utf-8")
        new.replace(self.directory / "shared" / rig.name)
        self.replace_file(self.loaded.replace(f'"{rig.name}"', f'"shared/{rig.name}"'))
        self.host.wait_for(lambda _: self.host.text() == self.file_text(), timeout=1)
        self.result(
            "set_transform", self.project, "animation=idle", "bone=tail", "channel=rotate",
            "time=0.25", "angle=5")

    def test_the_rig_may_arrive_after_the_project_that_needs_it(self):
        old_rig = self.directory / "player_idle.mskl"
        rig = json.loads(old_rig.read_text(encoding="utf-8"))
        rig["bones"].append({"name": "tail", "parent": "root"})
        new_rig = self.directory / "new.mskl"
        new_rig.write_text(json.dumps(rig), encoding="utf-8")
        for name in ("player_idle.mskl", "another.mskl"):
            with self.subTest(name):
                before = self.host.text()
                self.replace_file(
                    self.loaded.replace('"player_idle.mskl"', json.dumps(name))
                    .replace('"spine"', '"tail"'))
                state = self.host.wait_for(
                    lambda state: state["status"] == "Project load failed", timeout=1)
                self.assertEqual((self.host.text(), state["dirty"]), (before, False))
                self.host.say("wait 100")
                shutil.copyfile(new_rig, self.directory / name)
                self.host.wait_for(lambda _: self.host.text() == self.file_text(), timeout=1)

    def test_a_deleted_file_is_written_again_by_save(self):
        self.project.unlink()
        self.host.say("wait 100")
        state = self.host.state()
        self.assertEqual(
            (state["disk_prompt"], state["dirty"], state["serving"]), (False, False, True))
        self.host.say("save")
        self.assertEqual(self.file_text(), self.loaded)

    @unittest.skipUnless(shutil.which("git"), "needs git")
    def test_a_checkout_of_an_older_version_is_taken(self):
        def git(*arguments):
            subprocess.run(
                ["git", "-c", "user.name=test", "-c", "user.email=test@example.invalid",
                 *arguments], cwd=self.directory, check=True, capture_output=True)

        self.replace_file(self.loaded)
        self.host.say("wait 100")
        git("init")
        git("add", self.project.name)
        git("commit", "-m", "older")
        self.host.say("edit arm_l 0.1 33")
        self.host.say("save")
        git("commit", "-am", "newer")
        before = self.host.state()
        git("checkout", "HEAD~1", "--", self.project.name)
        after = self.host.wait_for(lambda state: state["undo"] == OUTSIDE, timeout=1)
        self.assertEqual(self.host.text(), self.loaded)
        self.assertEqual((after["undo_count"], after["dirty"]), (2, False))
        self.assert_same_view(before)


if __name__ == "__main__":
    test_marrow_live.main()
