"""Agents and other programs change the project while the person has a widget in use.

ImGui draws the real panels here. While the text cursor is in a field ImGui reports the text of
that field, whatever the project holds: replaced under it, the project gets the old value back.
A pressed button and an open drop-down edit a row by its position.

Usage: test_editor_text_fields.py <path to marrow> <path to marrow_live_host> [unittest options]
"""
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
import json
import os
import socket
import time
import unittest

import test_marrow_live
from test_marrow_live import LiveTestCase

EVENT = ("animation=idle", "event=footstep")


@unittest.skipUnless(os.name == "posix", "uses fcntl")
class TextFieldTests(LiveTestCase):
    def setUp(self):
        super().setUp()
        self.host = self.start_host()
        self.loaded = self.host.text()
        self.agents = ThreadPoolExecutor()
        self.addCleanup(self.agents.shutdown)

    def click(self, panel, field):
        self.host.say(f"panel {panel}")
        self.host.say(f"click {field}")
        self.assertIs(self.host.state()["typing"], True)

    def let_the_editor_close_the_field(self):
        """An edit of an agent that is saved, in place of the first event's text."""
        self.click("events", "String")
        edit = self.agent_sets_event("time=0.25", "string=agents")
        self.host.say("idle 10")
        self.assertEqual(edit.result()["editor"], {"unsaved": False})
        self.host.say("wait 5")

    def events(self, text):
        events = json.loads(text)["timeline_edits"]["animations"]["idle"]["events"]
        return [(event["time"], event["string"], event.get("int")) for event in events]

    def agent_sends(self, operation, *arguments):
        """A `marrow` command that has sent its edit to the editor and waits for the answer."""
        result = self.agents.submit(self.result, operation, self.project, *arguments)
        self.wait_for_request("commit")
        return result

    def agent_sets_event(self, *arguments):
        return self.agent_sends("set_event_keyframe", *EVENT, *arguments)

    def wait_for_request(self, kind):
        folder = self.directory / ".marrow-backups" / "player_idle.marrow.live"
        deadline = time.monotonic() + 10
        while not list(folder.glob(f"*.{kind}.request.json")):
            self.assertLess(time.monotonic(), deadline, f"no {kind} was sent")
            time.sleep(0.005)

    def commit_waits(self):
        command = self.stand_in()
        snapshot = command.request("snapshot")
        command.publish(
            "commit", base=snapshot["base"], text=self.edited(snapshot["text"]), label="Agent")
        self.assertIsNone(command.answer(timeout=0.2))
        return command

    def commit_behind_a_dialog(self):
        self.host.say("deciding on")
        command = self.stand_in()
        snapshot = command.request("snapshot")
        command.publish("commit", base=snapshot["base"], text=snapshot["text"], label="Agent")

    def refused_commit(self):
        self.host.say("block on")
        command = self.stand_in()
        snapshot = command.request("snapshot")
        answer = command.request(
            "commit", base=snapshot["base"], text=snapshot["text"], label="Agent")
        self.assertEqual(answer["code"], "agents_blocked")

    def replace_file(self, text):
        new = self.directory / "new"
        new.write_text(text, encoding="utf-8")
        new.replace(self.project)

    def assert_closed(self):
        """What the field has handed in by now is all there is."""
        self.host.say("wait 5")
        self.assertIs(self.host.state()["typing"], False)
        text = self.host.text()
        self.host.say("type more")
        self.host.say("wait 5")
        self.assertEqual(self.host.text(), text)
        self.assertEqual(self.host.state()["status"], "The field is closed. Click to go on")

    def test_an_edit_of_the_event_under_the_cursor_stays(self):
        for field in ("String", "Int"):
            with self.subTest(field):
                self.click("events", field)
                before = self.host.text()
                edit = self.agent_sets_event("time=0.25", f"string=for_{field}", "int=42")
                self.host.say("wait 50")
                self.assertFalse(edit.done())
                self.assertEqual(self.host.text(), before)

                self.host.say("idle 10")
                self.assertEqual(edit.result()["editor"], {"unsaved": False})
                self.assert_closed()
                self.assertEqual(self.events(self.host.text())[0], (0.25, f"for_{field}", 42))
                self.assertIs(self.host.state()["dirty"], False)
                self.assertEqual(self.host.text(), self.file_text())

    def test_an_event_inserted_before_the_typed_one_stays(self):
        self.click("events", "String")
        self.host.say("type mine")
        edit = self.agent_sets_event("time=0.1", "string=agents", "int=5")
        self.host.say("idle 10")
        self.assertEqual(edit.result()["editor"], {"unsaved": True})
        self.assert_closed()
        self.assertEqual(
            self.events(self.host.text())[:2], [(0.1, "agents", 5), (0.25, "mine", 7)])

    def test_a_pressed_button_removes_its_own_event(self):
        self.host.say("panel events")
        self.host.say("press Remove Key##events")
        edit = self.agent_sets_event("time=0.1", "string=agents")
        self.host.say("idle 60")
        self.host.say("wait 100")
        self.assertFalse(edit.done())
        self.host.say("release")
        self.assertEqual(edit.result()["editor"], {"unsaved": True})
        self.assertEqual(
            [event[1] for event in self.events(self.host.text())],
            ["agents", "editor_dust", "editor_right"])

    def test_an_open_drop_down_changes_its_own_event(self):
        self.host.say("panel events")
        self.host.say("push Event")
        edit = self.agent_sets_event("time=0.1", "string=agents")
        self.host.say("wait 50")
        self.assertFalse(edit.done())
        self.host.say("push dust_vfx")
        self.assertEqual(edit.result()["editor"], {"unsaved": True})
        events = json.loads(self.host.text())["timeline_edits"]["animations"]["idle"]["events"]
        self.assertEqual(
            [(event["string"], event["name"]) for event in events[:2]],
            [("agents", "footstep"), ("editor_left", "dust_vfx")])

    def test_a_choice_left_open_is_closed(self):
        for panel, field, edit in (
                ("events", "Event",
                 ("set_event_keyframe", *EVENT, "time=0.1", "string=agents")),
                ("colors", "Light RGBA/##ColorButton",
                 ("set_slot_color_keyframe", "animation=idle", "slot=body", "time=0.05",
                  'color={"r":0,"g":0,"b":1,"a":1}'))):
            with self.subTest(field):
                self.host.say(f"panel {panel}")
                self.host.say(f"push {field}")
                edit = self.agent_sends(*edit)
                self.host.say("idle 9")
                self.host.say("wait 20")
                self.assertIs(self.host.state()["popup"], True)
                self.assertFalse(edit.done())
                self.host.say("idle 10")
                self.assertEqual(edit.result()["editor"], {"unsaved": False})
                self.assertIs(self.host.state()["popup"], False)
                self.assertEqual(self.host.text(), self.file_text())

    def test_a_dialog_stays_open(self):
        self.host.say("panel project")
        self.host.say("push Create...")
        self.host.wait_for(lambda state: state["typing"], timeout=1)
        command = self.commit_waits()
        self.host.say("idle 10")
        self.assertIs(command.answer()["ok"], True)
        state = self.host.state()
        self.assertEqual((state["typing"], state["popup"]), (False, True))

    def test_the_weights_of_an_agent_stay(self):
        self.click("weights", "spine##weight")
        weights = [{"bone": "spine", "x": 64, "y": -80, "weight": 0.125},
                   {"bone": "arm_l", "x": 94, "y": -90, "weight": 0.875}]
        edit = self.agents.submit(
            self.result, "set_vertex_weights", self.project, "skin=mesh_base", "slot=body",
            "attachment=body_mesh", "vertices=" + json.dumps([{"index": 1, "influences": weights}]))
        self.wait_for_request("commit")
        self.host.say("idle 10")
        self.assertEqual(edit.result()["editor"], {"unsaved": False})
        self.assert_closed()
        self.assertIn("0.875", self.host.text())
        self.assertEqual(self.host.text(), self.file_text())

    def test_keys_go_nowhere_once_the_editor_closed_the_field(self):
        self.let_the_editor_close_the_field()
        self.host.say("seek 0.25")
        text = self.host.text()
        # Shift and the like do nothing alone, and a click may need them.
        self.host.say("key Ctrl")
        self.assertNotIn("closed", self.host.state()["status"])
        self.host.say("idle 10")
        for keys in ("key Backspace", "key Ctrl+Z", "key Space", "type more"):
            with self.subTest(keys):
                self.host.say(keys)
                self.host.say("wait 5")
                state = self.host.state()
                self.assertEqual(state["status"], "The field is closed. Click to go on")
                self.assertEqual((state["playing"], state["undo_count"]), (False, 1))
                self.assertEqual(self.host.text(), text)

        self.assertLess(self.host.state()["seconds_since_input"], 5)

        self.host.say("edit spine 0.25 40")
        self.assertIs(self.host.state()["dirty"], True)
        self.host.say("key Ctrl+S")
        state = self.host.state()
        self.assertIs(state["dirty"], False)
        self.assertIn("Saved", state["status"])

        self.host.say("click String")
        self.host.say("type mine")
        self.assertEqual(self.events(self.host.text())[0][1], "mine")

    def test_the_editor_says_that_it_closed_the_field(self):
        self.click("project", "Clip Duration")
        command = self.stand_in()
        command.publish("snapshot")
        self.host.say("idle 10")
        command.answer()
        self.assertEqual(
            self.host.state()["status"],
            "Closed the field for an agent or another program. Click to go on")

    def test_a_number_is_given_up_with_the_window(self):
        for panel, field, number in (("project", "Clip Duration", 1.5), ("events", "Time", 0.125)):
            with self.subTest(field):
                self.click(panel, field)
                self.host.say(f"type {number}")
                self.assertNotEqual(self.host.text(), self.loaded)
                self.host.say("leave-window")
                self.assert_closed()
                self.assertEqual(self.host.text(), self.loaded)
                self.assertEqual(self.host.state()["undo_count"], 0)

    def test_text_goes_on_after_a_look_at_another_window(self):
        self.click("events", "String")
        self.host.say("type mine")
        self.host.say("leave-window")
        self.host.say("wait 5")
        self.host.say("type _too")
        self.assertEqual(self.events(self.host.text())[0][1], "mine_too")

    def test_a_drag_that_ends_with_the_window_leaves_the_keys(self):
        self.host.say("panel project")
        self.host.say("drag Clip Duration")
        self.host.say("leave-window")
        self.host.say("release")
        self.host.say("wait 5")
        self.assertEqual(self.host.text(), self.loaded)
        self.host.say("key Space")
        self.assertIs(self.host.state()["playing"], True)

    def test_an_edit_replaces_what_the_panel_is_drawn_from(self):
        self.host.say("panel events")
        self.host.say("push Event")
        self.host.say("push dust_vfx")
        self.host.say("wait 5")
        # Reading what this one freed draws an empty list for one frame. Only a sanitizer sees it.
        self.host.say("panel constraints")
        self.host.say("push Add IK Constraint")
        self.host.say("wait 5")
        self.assertEqual(self.host.state()["undo_count"], 2)

    def test_a_change_of_the_file_stays(self):
        self.click("events", "String")
        theirs = self.loaded.replace('"editor_left"', '"from_git"')
        self.replace_file(theirs)
        self.host.say("wait 100")
        self.assertEqual(self.host.text(), self.loaded)
        self.host.say("idle 10")
        self.host.wait_for(lambda state: state["undo_count"] == 1, timeout=1)
        self.assert_closed()
        self.assertEqual(self.host.text(), theirs)
        self.assertIs(self.host.state()["dirty"], False)

    def test_a_changed_rig_waits_as_well(self):
        self.click("events", "String")
        rig = self.directory / "player_idle.mskl"
        rig.write_text(rig.read_text(encoding="utf-8") + "\n", encoding="utf-8")
        self.host.say("wait 100")
        self.assertNotIn("Hot-reloaded", self.host.state()["status"])
        self.assertIs(self.host.state()["typing"], True)
        self.host.say("idle 10")
        self.host.wait_for(lambda state: "Hot-reloaded" in state["status"], timeout=1)
        self.assert_closed()

    @contextmanager
    def socket_agent(self):
        """Sends a command over the agent socket and returns a function that reads the answer."""
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
        self.host.say(f"socket {port}")
        deadline = time.monotonic() + 5
        while True:
            try:
                agent = socket.create_connection(("127.0.0.1", port), timeout=5)
                break
            except ConnectionRefusedError:
                self.assertLess(time.monotonic(), deadline)
                time.sleep(0.01)
        with agent, agent.makefile("rw", encoding="utf-8") as lines:
            def send(op, **arguments):
                lines.write(json.dumps(
                    {"jsonrpc": "2.0", "id": "1", "op": op, "args": arguments}) + "\n")
                lines.flush()
                return lambda: json.loads(lines.readline())["result"]

            yield send

    def test_commands_of_the_socket_wait_as_well(self):
        with self.socket_agent() as send:
            self.click("events", "String")
            answer = send(
                "set_event_keyframe", animation="idle", event="footstep", time=0.25,
                string="agents")
            self.host.say("wait 100")
            self.assertEqual(self.host.text(), self.loaded)
            self.host.say("idle 10")
            self.assertIs(answer()["ok"], True)
        self.assert_closed()
        self.assertEqual(self.events(self.host.text())[0][:2], (0.25, "agents"))

    def test_commands_of_the_socket_wait_for_a_dialog(self):
        self.host.say("edit arm_l 0.1 33")
        mine = self.host.text()
        with self.socket_agent() as send:
            self.click("events", "String")
            self.host.say("leave")
            answer = send("undo")
            self.host.say("idle 10")
            self.host.say("wait 100")
            state = self.host.state()
            self.assertIs(state["typing"], True, "the dialog keeps the command waiting anyway")
            self.assertEqual((state["unsaved_prompt"], state["exits"]), (True, False))
            self.assertEqual(self.host.text(), mine)
            self.host.say("unsaved cancel")
            self.assertIs(answer()["ok"], True)
        self.assertEqual(self.host.text(), self.loaded)

    def test_a_field_is_closed_only_for_what_waits(self):
        rig = self.directory / "player_idle.mskl"
        rig.write_text("{", encoding="utf-8")
        self.host.wait_for(lambda state: "hot-reload failed" in state["status"], timeout=1)
        self.click("events", "String")
        self.host.say("idle 60")
        for name, happens in (
                ("nothing", lambda: None),
                ("the same text again", lambda: self.replace_file(self.file_text())),
                ("no project", lambda: self.replace_file("{")),
                ("a snapshot", lambda: self.stand_in().request("snapshot")),
                ("a commit that waits for a dialog too", self.commit_behind_a_dialog),
                ("a commit that is refused", self.refused_commit)):
            with self.subTest(name):
                happens()
                self.host.say("wait 100")
                self.assertIs(self.host.state()["typing"], True)

    def test_a_field_is_closed_after_ten_seconds_without_input(self):
        self.click("events", "String")
        command = self.commit_waits()
        self.host.say("idle 9")
        self.host.say("wait 20")
        self.assertIs(self.host.state()["typing"], True)
        self.host.say("type mine")
        self.assertIsNone(command.answer(timeout=1.2))
        self.host.say("idle 9.8")
        self.assertEqual(command.answer(timeout=1)["code"], "conflict")
        self.assert_closed()
        self.assertEqual(self.events(self.host.text())[0][1], "mine")

    def test_a_typed_number_is_handed_in(self):
        with self.subTest("an open edit, which holds snapshots too"):
            self.click("project", "Clip Duration")
            self.host.say("type 1.5")
            command = self.stand_in()
            command.publish("snapshot")
            self.assertIsNone(command.answer(timeout=0.2))
            self.host.say("idle 10")
            text = command.answer()["text"]
            self.assertIn('"duration": 1.5', text)
            self.assertEqual(self.host.text(), text)
            self.assertEqual(self.host.state()["undo_count"], 1)
            self.assert_closed()
            self.host.say("save")
        with self.subTest("a value that counts only once the field is left"):
            self.click("weights", "spine##weight")
            before = self.host.text()
            self.host.say("type 0.25")
            command = self.commit_waits()
            self.assertEqual(self.host.text(), before)
            self.host.say("idle 10")
            self.assertEqual(command.answer()["code"], "conflict")
            self.assertEqual(self.host.state()["undo_count"], 2)
            self.assertIn("0.25", self.host.text())
            self.assert_closed()

    def test_a_drag_is_never_cut_off(self):
        self.click("project", "Clip Duration")
        self.host.say("type 1.5")
        command = self.stand_in()
        command.publish("snapshot")
        self.host.say("idle 10")
        command.answer()
        # ImGui remembers which field was typed in last. Now that field is dragged.
        self.host.say("drag Clip Duration")
        self.host.say("idle 60")
        command.publish("snapshot")
        self.host.say("wait 300")
        self.assertIs(self.host.state()["dragging"], True)
        self.assertTrue(command.pending.exists())
        self.host.say("release")
        self.assertIs(command.answer()["ok"], True)

    def test_a_minimized_editor_answers(self):
        self.click("events", "String")
        self.host.say("type mine")
        self.host.say("minimize on")
        edit = self.agent_sets_event("time=0.25", "string=agents")
        self.host.say("idle 10")
        self.assertIs(edit.result(timeout=5)["ok"], True)
        self.host.say("minimize off")
        self.assert_closed()
        self.assertEqual(self.events(self.host.text())[0][1], "agents")

        self.host.say("press Remove Key##events")
        self.host.say("minimize on")
        edit = self.agent_sets_event("time=0.25", "string=again")
        self.host.say("idle 10")
        self.assertIs(edit.result(timeout=5)["ok"], True)
        self.host.say("minimize off")
        self.host.say("release")
        self.assertEqual(self.events(self.host.text())[0][1], "again")

        self.click("project", "Clip Duration")
        self.host.say("minimize on")
        command = self.stand_in()
        command.publish("snapshot")
        self.host.say("idle 10")
        self.assertIs(command.answer()["ok"], True)


if __name__ == "__main__":
    test_marrow_live.main()
