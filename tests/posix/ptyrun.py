#!/usr/bin/env python3
"""Run a command in a pty, feed scripted keys, render the final screen with pyte.

usage: ptyrun.py [--size 80x25] [--keys "text|<wait ms>|\\x1b..."] [--cursor R,C] [--colors] cmd args...
"""
import os, pty, sys, time, select, argparse, re, codecs
import pyte

ap = argparse.ArgumentParser()
ap.add_argument('--size', default='80x25')
ap.add_argument('--keys', default='')
ap.add_argument('--timeout', type=float, default=8)
ap.add_argument('--pre', default='', help='text already on the terminal before start')
ap.add_argument('--colors', action='store_true')
ap.add_argument('--raw', action='store_true')
ap.add_argument('--kitty', action='store_true')
ap.add_argument('--answer-cpr', action='store_true', default=True)
ap.add_argument('cmd', nargs=argparse.REMAINDER)
a = ap.parse_args()
cols, rows = map(int, a.size.split('x'))

screen = pyte.Screen(cols, rows)
stream = pyte.ByteStream(screen)
if a.pre:
    stream.feed(codecs.decode(a.pre, 'unicode_escape').encode('utf-8'))

pid, fd = pty.fork()
if pid == 0:
    os.environ['TERM'] = 'xterm-256color'
    os.environ.setdefault('COLORTERM', 'truecolor')
    import fcntl, termios, struct
    fcntl.ioctl(0, termios.TIOCSWINSZ, struct.pack('HHHH', rows, cols, 0, 0))
    os.execvp(a.cmd[0], a.cmd)

import fcntl, termios, struct
fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack('HHHH', rows, cols, 0, 0))
raw = b''
keys = [k for k in a.keys.split('|') if k != ''] if a.keys else []
start = time.time()
next_key_at = start + 0.6
def pump(t):
    global raw
    end = time.time() + t
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.02)
        if r:
            try:
                d = os.read(fd, 65536)
            except OSError:
                return False
            if not d:
                return False
            raw += d
            # answer cursor position requests like a real terminal: with the
            # position after everything written before the request
            while b'\x1b[6n' in d:
                i = d.index(b'\x1b[6n')
                stream.feed(d[:i])
                os.write(fd, f'\x1b[{screen.cursor.y+1};{screen.cursor.x+1}R'.encode())
                d = d[i + 4:]
            if a.kitty and b'\x1b[?u' in d:
                os.write(fd, b'\x1b[?0u')
            if b'\x1b[c' in d:
                os.write(fd, b'\x1b[?62;22c')
            stream.feed(d)
    return True
alive = True
while alive and time.time() - start < a.timeout:
    alive = pump(0.05)
    if keys and time.time() >= next_key_at:
        k = keys.pop(0)
        m = re.fullmatch(r'<(\d+)>', k)
        if m:
            next_key_at = time.time() + int(m.group(1)) / 1000
        else:
            os.write(fd, codecs.decode(k, 'unicode_escape').encode('latin-1') if '\\x' in k else k.encode())
            next_key_at = time.time() + 0.15
    try:
        wp, st = os.waitpid(pid, os.WNOHANG)
        if wp:
            pump(0.1)
            break
    except ChildProcessError:
        break
else:
    if alive:
        os.kill(pid, 9)
for y in range(rows):
    line = screen.display[y]
    print(f'{y:2}|{line}|')
print(f'cursor=({screen.cursor.y},{screen.cursor.x})')
if a.colors:
    for y in range(rows):
        cells = [screen.buffer[y][x] for x in range(cols)]
        segs = []
        for x, c in enumerate(cells):
            k = (c.fg, c.bg, c.blink, c.underscore)
            if not segs or segs[-1][0] != k:
                segs.append([k, x, ''])
            segs[-1][2] += c.data
        if any(s[0] != ('default', 'default', False, False) for s in segs):
            print(y, [(s[0][0], s[0][1], s[1], s[2].rstrip()) for s in segs if s[2].strip() or s[0][1] != 'default'][:8])
if a.raw:
    print(repr(raw[-1500:]))
