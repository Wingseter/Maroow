"""Drive `marrow_live_host`, the editor without its window, from Python tests.

A LiveHost line, one per `say`:
  state | text                              what the editor shows; the project text
  edit <bone> <time> <angle>                the person sets a rotate key in `idle`
  undo | redo | save | reload | saveas <path> | open <path>
  save-after-replacing <file>               <file> becomes the project file unseen, then Save
  new <file> <rig> <atlas>                  a project that is not saved yet
  disk load|keep                            the answer to "The project file changed on disk"
  leave | unsaved save|cancel               Quit; the answer to "Save changes?"
  gesture begin|end | deciding on|off       a drag; an open dialog
  block on|off | follow on|off              the switches of the Agent panel
  input | idle <seconds>                    the person touches the editor; did so long ago
  play on|off | animation <name> | seek <time> | camera <x> <y> <zoom>
  select bone <name> | select key <bone> <time>
  on-snapshot <count> edit <bone> <time> <angle>
                                            that edit after each of the next snapshots
  panel events|project|weights|constraints  ImGui draws this panel from now on
  click <field> | type <text>               a double click on the field, of the first row; types
  push <widget> | press <widget> | release  a click; holds the mouse button down; lets go
  drag <field>                              presses the field and moves the mouse
  key Backspace|Space|Ctrl|Ctrl+S|Ctrl+Z    presses the key and lets it go
  leave-window                              another window gets the focus
  minimize on|off                           nothing is drawn
  socket <port>                             serves commands of the agent socket too
  crash snapshot|commit claimed|adopted|saved|handled
                                            the editor dies at that point of a request
  wait <ticks> | quit
"""
import json
import os
import signal
import subprocess
import tempfile
import threading
import time
import uuid

if os.name == "posix":
    import fcntl

ANSWER_TIMEOUT = 30
# Whoever reads what was freed gets nonsense at once (macOS, glibc) and not only under a sanitizer.
OVERWRITE_FREED_MEMORY = {"MallocScribble": "1", "MALLOC_PERTURB_": "85"}


class LiveHost:
    """An editor that has `project` open, until `close` or the end of a `with` block."""

    def __init__(self, executable, project):
        # Without a settings directory of its own it would write the recent projects of
        # whoever runs the tests.
        self._settings = tempfile.TemporaryDirectory(prefix="marrow-live-settings-")
        self.process = subprocess.Popen(
            [executable, str(project)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            text=True, encoding="utf-8", bufsize=1,
            env={**os.environ, "MARROW_CONFIG_HOME": self._settings.name, **OVERWRITE_FREED_MEMORY})
        self.started = self._read()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def _read(self):
        watchdog = threading.Timer(ANSWER_TIMEOUT, self.process.kill)
        watchdog.start()
        try:
            line = self.process.stdout.readline()
        finally:
            watchdog.cancel()
        if not line:
            raise AssertionError(f"the host ended with {self.process.wait()}")
        return json.loads(line)

    def send(self, line):
        self.process.stdin.write(line + "\n")

    def say(self, line):
        self.send(line)
        answer = self._read()
        if isinstance(answer, dict) and answer.get("ok") is False:
            raise AssertionError(f"{line}: {answer.get('error', 'refused')}")
        return answer

    def state(self):
        return self.say("state")

    def text(self):
        return self.say("text")

    def wait_for(self, condition, timeout=5):
        """The first state `condition` holds for."""
        deadline = time.monotonic() + timeout
        while True:
            state = self.state()
            if condition(state):
                return state
            if time.monotonic() > deadline:
                raise AssertionError(f"it did not happen within {timeout} s: {state}")
            time.sleep(0.01)

    def kill(self):
        self.process.send_signal(signal.SIGKILL)
        self.process.wait()

    def close(self):
        if self.process.poll() is None:
            self.send("quit")
            try:
                self.process.wait(ANSWER_TIMEOUT)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()
        self.process.stdin.close()
        self.process.stdout.close()
        self._settings.cleanup()


def presence_is_held(project):
    path = project.parent / ".marrow-backups" / f"{project.name}.editor.lock"
    if not path.exists():
        return False
    with open(path, "rb") as file:
        try:
            fcntl.flock(file, fcntl.LOCK_SH | fcntl.LOCK_NB)
        except BlockingIOError:
            return True
    return False


class StandInCommand:
    """The command's side of the protocol, to send what `marrow` never would."""

    def __init__(self, project):
        self.folder = project.parent / ".marrow-backups" / f"{project.name}.live"
        self.id = f"{os.getpid()}-{uuid.uuid4().hex[:8]}"
        self.count = 0
        self._lock = open(self.folder / f"{self.id}.lock", "wb")
        fcntl.flock(self._lock, fcntl.LOCK_EX | fcntl.LOCK_NB)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def publish(self, kind, **members):
        self.count += 1
        self.pending = self.folder / f"{self.id}.{self.count}.{kind}.request.json"
        unfinished = self.pending.with_name(self.pending.name + ".tmp")
        unfinished.write_text(json.dumps({"v": 1, "kind": kind, **members}), encoding="utf-8")
        unfinished.rename(self.pending)

    def answer(self, timeout=5):
        """The answer to the last request, or None when it does not come in time."""
        path = self.folder / f"{self.id}.{self.count}.answer.json"
        deadline = time.monotonic() + timeout
        while not path.exists():
            if time.monotonic() > deadline:
                return None
            time.sleep(0.002)
        answer = json.loads(path.read_text(encoding="utf-8"))
        path.unlink()
        return answer

    def request(self, kind, **members):
        self.publish(kind, **members)
        answer = self.answer()
        if answer is None:
            raise AssertionError(f"no answer to {self.pending.name}")
        return answer

    def close(self):
        for path in self.folder.glob(f"{self.id}.*"):
            path.unlink()
        self._lock.close()
