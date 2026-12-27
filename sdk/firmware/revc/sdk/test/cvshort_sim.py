#!/usr/bin/env python3
"""cvshort_sim.py -- the way back to the menu on a console with short reads.

    python3 -I cvshort_sim.py PLUGIN.elf [--mhz N] [--reads 240,280,700] [--need 270] [--report]

A Z80 holds the cart's select low for about 560-700 ns on a data read. The
Collectorvision Phoenix (its public FPGA core: T80se, a clock enable each
seven of 25 MHz) holds it for one T-state, 280. Core 1 has to see two things
on the way back (cvhome.h):

  header   the BIOS reading $8000 after a reset, which is what tells RESET
           from everything else. After the controllers' way back the console
           goes round from RST 0 and reads it again and again until it is
           seen. 'play' is the check as games run (it must be a long one: an
           all-zero address passes by on a Z80's way to a refresh), 'forced'
           the one once the kernel is all RST 0 (home_task).
  park     the handoff (midihello/handoff.asm) parked in console RAM and
           reading $8024-$8027. HT_PARKED of them, in a row, and core 0
           starts the menu; not seen, it waits PARK_GIVE_UP_US (20 s) with
           the screen black.

This runs the plugin's own object code (cvframes_sim.py's interpreter) for
both, on reads of each length at every phase of the loop, and prints how many
of each are taken. On reads of --need ns or more the console must be seen
parked, every park read taken, and at least one forced header read in ten (the
BIOS comes round again and again).
The 700 ns reads are also run with the address still settling as the select
falls (up to 110 ns, and 260) and with the pins disturbed for 30 ns from the
select's fall and from the cart's byte changing, as CVSERVE.md has them: the
console must be seen parked there too. --report only prints.
"""
import argparse, multiprocessing, os, random, re, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cvframes_sim as fs
cs = fs.cs
NCART = cs.NCART

_step = cs.CPU.step
def step(self):                            # what the games' loops don't use: ldrh [rn, rm, lsl #1], mla, clz, shifts by a register
    c = self.code.get(self.r[15])
    if c and c[0].split('.')[0] == 'mla' and not self.it:
        d, n, m, a = (self.reg(x) for x in c[1].split(','))
        self.r[d] = self.r[n] * self.r[m] + self.r[a] & 0xffffffff
        self.r[15] += c[2]; self.t += 2 * cs.CYCLE; return
    if c and not self.it and (c[0].split('.')[0] == 'clz' or re.fullmatch('ls[lr]s?', c[0].split('.')[0]) and '#' not in c[1]):
        x = [self.reg(y) for y in c[1].split(',')]
        if c[0].startswith('clz'): v = 32 - self.r[x[1]].bit_length()
        else:
            a, n = self.r[x[-2]], self.r[x[-1]] & 0xff
            v = (a << n if c[0][2] == 'l' else a >> n) & 0xffffffff
            if c[0].split('.')[0].endswith('s'): self.nz(v)
        self.r[x[0]] = v; self.r[15] += c[2]; self.t += cs.CYCLE; return
    if c and c[0].split('.')[0] == 'ldrh' and not self.it:
        rt, mem = c[1].split('[')
        b = [x.strip(' ]') for x in mem.split(',')]
        a = self.r[self.reg(b[0])] + (self.operand2(b[1:]) if len(b) > 1 else 0) & 0xffffffff
        self.r[self.reg(rt.strip(' ,'))] = self.rd(a & ~3) >> (8 * (a & 2)) & 0xffff
        self.r[15] += c[2]; self.t += 2 * cs.CYCLE; return
    _step(self)
cs.CPU.step = step


class Pins:
    """reads of addrs, ns long, from any phase; settle: the address lines change up to that long after nCART falls"""
    def __init__(self, addrs, ns, gap, rng, settle=0, hit=0.0):
        ev, self.falls, self.rng, self.hit, self.chg = [(0.0, NCART)], [], rng, hit, (-1e9, None)
        t, old = 1000.0, cs.raw(0x7000)
        for a in addrs:
            t += gap + rng.uniform(0, 300)
            new, v = cs.raw(a & 0x7fff), old
            if not settle: ev.append((t - 20, new | NCART)); v = new
            ev.append((t, v))
            for at, g in sorted((t + rng.uniform(0, settle), g) for g in range(15) if (v ^ new) >> g & 1):
                v ^= 1 << g; ev.append((at, v))
            ev.append((t + ns, new | NCART))
            ev.append((t + ns + 30, cs.raw(0x7000 | rng.randrange(128)) | NCART)); old = ev[-1][1] & 0x7fff
            self.falls.append(t); t += ns
        self.ev, self.end, self.i, self.f = ev, t + 700, 0, -1

    def at(self, t):                       # (time only goes forward)
        while self.i + 1 < len(self.ev) and self.ev[self.i + 1][0] <= t: self.i += 1
        while self.f + 1 < len(self.falls) and self.falls[self.f + 1] <= t: self.f += 1
        v = self.ev[self.i][1]
        if self.hit and not v & NCART and (t - self.falls[self.f] <= 30 or 0 <= t - self.chg[0] <= 30) and self.rng.random() < self.hit:
            for g in range(16):
                if self.rng.random() < 0.2: v ^= 1 << g
        return v

    def out(self, t, b):
        if b != self.chg[1]: self.chg = (t, b)


class Machine:
    def __init__(self, elf, funcs):
        self.cpu = fs.CPU(elf, funcs)
        self.cpu.banks = []

    def start(self, func, pins, regs):
        cpu = self.cpu
        cpu.t, cpu.it, cpu.ram, cpu.r, cpu.outs = 0.0, [], {}, [0] * 16, []
        self.timer = []
        def mmio_r(a):
            if a == cs.SIO_IN: return pins.at(cpu.t - 2 * cs.CYCLE)
            if a == cs.TIMER: self.timer.append(cpu.t); return 5_000_000 + int(cpu.t / 1000)
            raise KeyError(hex(a))
        cpu.mmio_r, cpu.mmio_w = mmio_r, lambda a, v: pins.out(cpu.t + 3 * cs.CYCLE, v >> 16 & 0xff)
        for k, v in regs.items(): cpu.r[k] = v
        cpu.r[13], cpu.r[14], cpu.r[15] = 0x20200000, cs.RET | 1, func & ~1
        return cpu


def one(cpu, name):                        # a symbol, or the copy GCC made of it (.constprop.0)
    return cpu.sym[next(k for k in cpu.sym if k == name or k.startswith(name + '.'))][0]


def park(elf, ns, n, seed, settle=0, hit=0.0, loop=None, arg=2):
    """the share of the park's reads the handoff's loop takes, and whether it saw the console parked"""
    rng = random.Random(seed)
    loop = loop or ('serve_handoff' if 'serve_handoff' in cs.CPU(elf, []).sym else 'serve_traced')
    pins = Pins([0x8024 + k % 4 for k in range(n)], ns, 1200, rng, settle, hit)
    m = Machine(elf, [loop])
    cpu = m.start(one(m.cpu, loop), pins, {0: arg if "constprop" in loop else 0x20100000, 1: arg})      # (cvkernel.c's: the image, HT_Y_RESET)
    ut = one(cpu, 'ht_u')
    for v in range(256):                   # ht_unperm_init: lo[256], hi[128], halfwords
        cpu.wr(ut + 2 * v, sum(1 << cs.ADDR_GPIO[g] for g in range(8) if v >> g & 1), 2)
        if v < 128: cpu.wr(ut + 512 + 2 * v, sum(1 << cs.ADDR_GPIO[8 + g] for g in range(7) if v >> g & 1), 2)
    while cpu.t < pins.end: cpu.step()
    taken = sum(any(t < x < t + ns + 500 for x in m.timer) for t in pins.falls)
    p = one(cpu, 'parked')
    return taken / n, bool(cpu.ram.get(p & ~3, 0) >> (8 * (p & 3)) & 0xff)


def header(elf, ns, n, seed, forced):
    """the share of single $8000 reads that end the bus loop as RESET"""
    rng = random.Random(seed)
    sym = cs.CPU(elf, []).sym
    new = 'cvf_serve2' in sym
    m = Machine(elf, ['cvf_serve2'] if new else ['serve', 'on_header'] + (['on_select'] if 'f_ready' in sym else []))
    entry = one(m.cpu, 'cvf_serve2' if new else 'serve')
    traced = {v[0] & ~1 for k, v in sym.items() if k == 'serve_traced' or k.startswith('serve_traced.')}   # (GCC may make two)
    hits = 0
    for _ in range(n):
        pins = Pins([0x8000], ns, 0, rng)
        regs = {}
        cpu = m.start(entry, pins, regs)
        if new:
            sv = sym['sv'][0]
            old = 4 * (sym['sv'][1] == 36)  # (before cvframes_controller2(): four reports, not eight)
            cpu.ram[sv + 4], cpu.ram[sv + 20 - old] = sym['list_ram'][0], sym['fixed_ram'][0]
            if forced: cpu.ram[sv + 36 - old] = 0x80000000                    # UNHDR_ANY
            cpu.r[0] = sv
        elif 'win_mask' in sym:            # the kernel's mailbox window: matches nothing
            cpu.ram[sym['win_mask'][0]], cpu.ram[sym['win_val'][0]] = 0, 1 << 31
        calls = 0
        try:
            while cpu.t < pins.end:
                if cpu.r[15] in traced:    # cvkernel.c: the first is the boot's (done), the next RESET's
                    calls += 1
                    if calls == 2: hits += 1; break
                    cpu.r[15] = cpu.r[14] & ~1; continue
                if not new and not traced and calls == 0 and cpu.r[15] == entry: calls = 1
                cpu.step()
                t0 = next((k for k in sym if k == 't_serve'), None)
                if t0 and not new: cpu.ram[sym[t0][0]] = 0               # (long past the boot)
        except cs.Stop: hits += 1
        except KeyError:                   # (gone into code that isn't loaded: the handoff's)
            if cpu.r[15] in cpu.code: raise
            hits += 1
    return hits / n


def none(): return 1.0


def job(a):
    mhz, f, args = a
    cs.set_mhz(mhz)
    return f(*args)


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('elf')
    ap.add_argument('--mhz', type=float, default=150)
    ap.add_argument('--reads', default='200,240,260,280,300,320,350,700')
    ap.add_argument('--need', type=float, default=270)
    ap.add_argument('--n', type=int, default=90)
    ap.add_argument('--report', action='store_true')
    ap.add_argument('--loop', help='only the park, in this function (the menu\'s, the built-in players\')')
    ap.add_argument('--arg', type=int, default=2, help='...and its phase, htrace.h\'s (2: HT_Y_RESET; the menu\'s HT_S_HANDOFF: 0)')
    a = ap.parse_args()
    if a.n < 80: ap.error('--n: 80 or more (HT_PARKED is 64 in a row)')
    reads = [float(x) for x in a.reads.split(',')]
    extra = [('settling 110 ns', 110, 0.0), ('settling 260 ns', 260, 0.0), ('disturbed pins', 0, 0.6), ('settling 110 ns, disturbed', 110, 0.3)]
    jobs = []
    for ns in reads:
        if a.loop: jobs += [(a.mhz, park, (a.elf, ns, a.n, 1, 0, 0.0, a.loop, a.arg)), (a.mhz, none, ()), (a.mhz, none, ())]; continue
        jobs += [(a.mhz, park, (a.elf, ns, a.n, 1)), (a.mhz, header, (a.elf, ns, a.n, 2, False)), (a.mhz, header, (a.elf, ns, a.n, 3, True))]
    jobs += [(a.mhz, park, (a.elf, 700.0, 3 * a.n, 4, s, h, a.loop, a.arg)) for _, s, h in extra]
    with multiprocessing.Pool(min(6, os.cpu_count() or 2)) as pool: out = pool.map(job, jobs, 1)
    bad = 0
    for i, ns in enumerate(reads):
        (p, done), play, forced = out[3 * i:3 * i + 3]
        short = ns >= a.need and (p < 1 or not done or forced < 0.1)
        bad += short
        if a.loop: print('  %4.0f ns reads: park %5.1f%% %s' % (ns, 100 * p, 'seen' if done else 'NOT SEEN  <-')); continue
        print('  %4.0f ns reads: park %5.1f%% %-10s | header: forced %5.1f%%, play %5.1f%%%s'
              % (ns, 100 * p, 'seen' if done else 'NOT SEEN', 100 * forced, 100 * play, '  <- too few' if short else ''))
    for (name, _, _), (p, done) in zip(extra, out[3 * len(reads):]):
        bad += not done
        print('   700 ns, %-27s park %5.1f%% %s' % (name + ':', 100 * p, 'seen' if done else 'NOT SEEN'))
    print('cvshort_sim: %g MHz: %s' % (a.mhz, 'reported' if a.report else 'ok' if not bad else 'FAILED'))
    sys.exit(1 if bad and not a.report else 0)
