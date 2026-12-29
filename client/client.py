#!/usr/bin/env python3
"""Wisielec client: connection and login screen."""

import errno
import os
import queue
import select
import socket
import struct
import threading
import tkinter as tk

MSG_C2S_LOGIN = 0x01
MSG_S2C_ERROR = 0x80
MSG_S2C_LOGIN_OK = 0x81
ERR_NICK_TAKEN = 0x01

CONNECT_TIMEOUT = 5.0
RESPONSE_TIMEOUT = 5.0


class ProtocolError(Exception):
    pass


def encode_frame(msg_type: int, payload: bytes = b"") -> bytes:
    return struct.pack("!BH", msg_type, len(payload)) + payload


def recv_exact(sock: socket.socket, size: int) -> bytes:
    data = bytearray()
    while len(data) < size:
        chunk = sock.recv(size - len(data))
        if not chunk:
            raise ConnectionError("Serwer zamknął połączenie.")
        data.extend(chunk)
    return bytes(data)


def recv_frame(sock: socket.socket):
    header = recv_exact(sock, 3)
    msg_type, payload_len = struct.unpack("!BH", header)
    payload = recv_exact(sock, payload_len) if payload_len else b""
    return msg_type, payload


def connect_tcp(host: str, port: int, timeout: float) -> socket.socket:
    try:
        addrs = socket.getaddrinfo(host, port, type=socket.SOCK_STREAM)
    except socket.gaierror as exc:
        raise ConnectionError(f"Nieprawidłowy adres serwera: {exc}") from exc

    last_error = None
    for family, socktype, proto, _, sockaddr in addrs:
        sock = socket.socket(family, socktype, proto)
        sock.setblocking(False)
        try:
            result = sock.connect_ex(sockaddr)
            if result not in (0, errno.EINPROGRESS, errno.EWOULDBLOCK, errno.EAGAIN, errno.EINTR):
                last_error = OSError(result, os.strerror(result))
                sock.close()
                continue
            if result != 0:
                _, writable, _ = select.select([], [sock], [], timeout)
                if not writable:
                    last_error = TimeoutError("Przekroczono czas łączenia.")
                    sock.close()
                    continue
                so_error = sock.getsockopt(socket.SOL_SOCKET, socket.SO_ERROR)
                if so_error != 0:
                    last_error = OSError(so_error, os.strerror(so_error))
                    sock.close()
                    continue
            sock.settimeout(timeout)
            return sock
        except OSError as exc:
            last_error = exc
            sock.close()
    raise ConnectionError(f"Nie można połączyć z serwerem: {last_error}")


class App(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("Wisielec")
        self.resizable(False, False)

        self.sock = None
        self.busy = False
        self.events = queue.Queue()

        self.status_var = tk.StringVar(value="")
        self.ip_var = tk.StringVar(value="127.0.0.1")
        self.port_var = tk.StringVar(value="8888")
        self.nick_var = tk.StringVar(value="")

        self._build_connect_view()
        self._build_connected_view()
        self.connect_view.pack(fill="both", expand=True)

        self.protocol("WM_DELETE_WINDOW", self._on_close)
        self.after(50, self._poll_events)

    def _build_connect_view(self):
        self.connect_view = tk.Frame(self, padx=16, pady=16)

        fields = (("Adres IP:", self.ip_var), ("Port:", self.port_var), ("Nick:", self.nick_var))
        self.inputs = []
        for row, (label, var) in enumerate(fields):
            tk.Label(self.connect_view, text=label).grid(row=row, column=0, sticky="w", pady=4)
            entry = tk.Entry(self.connect_view, textvariable=var, width=28)
            entry.grid(row=row, column=1, sticky="we", padx=(8, 0), pady=4)
            entry.bind("<Return>", lambda _event: self._on_connect())
            self.inputs.append(entry)

        self.connect_button = tk.Button(self.connect_view, text="Połącz", command=self._on_connect)
        self.connect_button.grid(row=len(fields), column=1, sticky="e", pady=(10, 0))
        tk.Label(self.connect_view, textvariable=self.status_var, fg="firebrick",
                 wraplength=320, justify="left").grid(
            row=len(fields) + 1, column=0, columnspan=2, sticky="w", pady=(10, 0))

    def _build_connected_view(self):
        self.connected_view = tk.Frame(self, padx=16, pady=16)
        self.connected_var = tk.StringVar(value="")
        tk.Label(self.connected_view, textvariable=self.connected_var, justify="left").pack(anchor="w")
        tk.Label(self.connected_view, text="Lobby pojawi się w kolejnym etapie.",
                 fg="gray").pack(anchor="w", pady=(12, 0))

    def _set_busy(self, busy: bool):
        self.busy = busy
        state = tk.DISABLED if busy else tk.NORMAL
        for entry in self.inputs:
            entry.configure(state=state)
        self.connect_button.configure(state=state)

    def _on_connect(self):
        if self.busy:
            return
        host = self.ip_var.get().strip()
        if not host:
            self.status_var.set("Podaj adres serwera.")
            return
        try:
            port = int(self.port_var.get().strip())
            if not 1 <= port <= 65535:
                raise ValueError
        except ValueError:
            self.status_var.set("Nieprawidłowy port.")
            return
        nick = self.nick_var.get().strip()
        nick_bytes = nick.encode("utf-8")
        if not nick:
            self.status_var.set("Podaj nick.")
            return
        if len(nick_bytes) > 255:
            self.status_var.set("Nick jest zbyt długi (maks. 255 bajtów UTF-8).")
            return

        self._set_busy(True)
        self.status_var.set("Łączenie...")
        existing_sock = self.sock
        threading.Thread(
            target=self._login_worker,
            args=(existing_sock, host, port, nick, nick_bytes),
            daemon=True,
        ).start()

    def _login_worker(self, existing_sock, host, port, nick, nick_bytes):
        sock = existing_sock
        try:
            if sock is None:
                sock = connect_tcp(host, port, CONNECT_TIMEOUT)
            payload = bytes((len(nick_bytes),)) + nick_bytes
            sock.sendall(encode_frame(MSG_C2S_LOGIN, payload))
            msg_type, response = recv_frame(sock)
            if msg_type == MSG_S2C_ERROR and response == bytes((ERR_NICK_TAKEN,)):
                self.events.put(("nick_taken", sock, nick))
            elif msg_type == MSG_S2C_LOGIN_OK and len(response) == 6:
                player_id, max_players, max_errors = struct.unpack("!IBB", response)
                self.events.put(("ok", sock, nick, player_id, max_players, max_errors))
            else:
                raise ProtocolError("Nieoczekiwana odpowiedź serwera.")
        except (OSError, ConnectionError, ProtocolError) as exc:
            if sock is not None:
                try:
                    sock.close()
                except OSError:
                    pass
            message = str(exc) or "Błąd połączenia."
            self.events.put(("error", None, message))

    def _poll_events(self):
        try:
            while True:
                self._handle_event(self.events.get_nowait())
        except queue.Empty:
            pass
        self.after(50, self._poll_events)

    def _handle_event(self, event):
        kind = event[0]
        if kind == "nick_taken":
            _, sock, nick = event
            self.sock = sock
            self._set_busy(False)
            self.status_var.set(f"Nick „{nick}” jest już zajęty. Podaj inny.")
            self.nick_var.set("")
            self.inputs[2].focus_set()
        elif kind == "ok":
            _, sock, nick, player_id, max_players, max_errors = event
            self.sock = sock
            sock.settimeout(None)
            self.connect_view.pack_forget()
            self.connected_var.set(
                f"Połączono jako {nick} (ID: {player_id}).\n"
                f"Maks. graczy w grze: {max_players}, maks. błędów: {max_errors}."
            )
            self.connected_view.pack(fill="both", expand=True)
        elif kind == "error":
            _, _sock, message = event
            self.sock = None
            self._set_busy(False)
            self.status_var.set(message)

    def _on_close(self):
        if self.sock is not None:
            try:
                self.sock.close()
            except OSError:
                pass
        self.destroy()


def main():
    App().mainloop()


if __name__ == "__main__":
    main()
