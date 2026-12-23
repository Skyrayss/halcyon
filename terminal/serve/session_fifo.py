# Copied from Basalt v0.9.0 (MIT, Copyright (c) 2026 Jesús Gulfo): serve/session_fifo.py
# Kept verbatim; see NOTICE and third_party/basalt/LICENSE.
"""Session-sticky turn queue for the single-slot engine.

The plain FIFO hands the slot to whichever request arrived first. With two conversations open (two Pi tasks), every
turn switches the slot to the other conversation and the K/V of the one that just ran is dropped: each turn reads its
prompt again (the client reports the cache miss). This queue keeps the slot for the session that last ran while that
session is still active: a request of another session waits up to `idle_s` seconds after the last release for the
current session's next turn, and takes the slot once the current session stays idle that long.

Compatible with `threading.Lock` as used by the server: `acquire(blocking=False)`, `acquire(timeout=...)`, `release()`,
`with fifo:`. Only `acquire(..., session=...)` (the single-slot request path) takes part in the session stickiness.
"""
from __future__ import annotations

import threading
import time


class _Waiter:
    __slots__ = ("session", "tid")

    def __init__(self, session, tid):
        self.session = session
        self.tid = tid


class SessionFifo:
    """A lock whose free turn goes to the current session's next request while that session is active."""

    def __init__(self, idle_s: float = 0.0, tool_hold_s: float | None = None, activity_stale_s: float = 60.0):
        self.idle_s = max(0.0, float(idle_s))
        # Pi's session-activity extension says whether a session's task is still running; a heartbeat older than
        # this is treated as idle (the extension's process died)
        self.activity_stale_s = max(1.0, float(activity_stale_s))
        self._activity: dict[str, tuple[bool, float]] = {}
        # a reply that carried a tool call means the client is still working on its task: hold the slot longer
        self.tool_hold_s = max(self.idle_s, float(idle_s if tool_hold_s is None else tool_hold_s))
        self._hold_s = self.idle_s
        self._last_tools = False
        self._cv = threading.Condition()
        self._held = False
        self._current: str | None = None      # session of the last holder (None: it named no session)
        self._released_at = 0.0
        self._waiters: list[_Waiter] = []

    def _session_active(self, sid: str | None) -> bool:
        """The session's task is running, as Pi's session-activity extension last said (with a fresh heartbeat)."""
        if not sid:
            return False
        a = self._activity.get(sid)
        return bool(a and a[0] and time.monotonic() - a[1] < self.activity_stale_s)

    def _pick(self):
        """The waiter to grant now (lock free), or None while the current session may still send its next turn."""
        if not self._waiters:
            return None
        if self._current is not None:
            # a request with no session (Pi's compaction summary: cacheRetention "none" drops the session headers)
            # belongs to the conversation that is active: it goes ahead with the current session
            for w in self._waiters:
                if w.session == self._current or w.session is None:
                    return w
            # the extension says the task is still running (tool, user prompt, ...): hold regardless of timeouts
            if self._session_active(self._current):
                return None
            if self._hold_s > 0 and time.monotonic() - self._released_at < self._hold_s:
                return None
        return self._waiters[0]

    def _hold_left(self) -> float | None:
        """Seconds until the current session's hold lapses, or None when there is no hold."""
        if self._current is not None:
            if self._session_active(self._current):
                return float(self.activity_stale_s)
            if self._hold_s > 0:
                return max(0.0, self._hold_s - (time.monotonic() - self._released_at))
        return None

    def acquire(self, blocking: bool = True, timeout: float | None = None, session: str | None = None) -> bool:
        with self._cv:
            if not self._held and not self._waiters:
                # fast path, unless the slot is still held for another session (the hold after its last reply):
                # a request of another session that arrives inside that hold waits it out like a queued one
                hold = self._hold_left() or 0.0
                if not (session is not None and self._current is not None and session != self._current and hold > 0):
                    self._held = True
                    self._last_tools = False        # a request that never calls note_reply (cancel, drop) is no tool reply
                    if session is not None:
                        self._current = session
                    return True
            if not blocking:
                return False
            w = _Waiter(session, threading.get_ident())
            self._waiters.append(w)
            deadline = None if timeout is None or timeout < 0 else time.monotonic() + timeout
            try:
                while True:
                    if not self._held and self._pick() is w:
                        self._waiters.remove(w)
                        self._held = True
                        self._last_tools = False
                        if session is not None:
                            self._current = session
                        return True
                    wait = self._hold_left()
                    if deadline is not None:
                        left = deadline - time.monotonic()
                        if left <= 0:
                            if w in self._waiters:
                                self._waiters.remove(w)
                            return False
                        wait = left if wait is None else min(wait, left)
                    if wait is not None and wait <= 0:
                        wait = 0.005
                    self._cv.wait(wait)
            except BaseException:
                if w in self._waiters:
                    self._waiters.remove(w)
                    self._cv.notify_all()
                raise

    def set_activity(self, session: str, active: bool) -> None:
        """Pi's session-activity extension: is this session's task still running (agent_start / agent_settled)?"""
        with self._cv:
            self._activity[session] = (bool(active), time.monotonic())
            if session == self._current and not active:
                # the task settled (final answer, manual stop, shutdown): the short hold starts now
                self._released_at = time.monotonic()
                self._hold_s = self.idle_s
            self._cv.notify_all()

    def note_reply(self, had_tool: bool) -> None:
        """The reply this request just finished: did it carry a tool call (the client's task goes on)?"""
        self._last_tools = bool(had_tool)

    def release(self) -> None:
        with self._cv:
            self._held = False
            self._released_at = time.monotonic()
            self._hold_s = self.tool_hold_s if self._last_tools else self.idle_s
            self._cv.notify_all()

    def __enter__(self):
        self.acquire()
        return self

    def __exit__(self, *exc):
        self.release()
        return False

    # introspection for the status page / tests
    def waiting(self) -> int:
        with self._cv:
            return len(self._waiters)

    def current_session(self):
        with self._cv:
            return self._current
