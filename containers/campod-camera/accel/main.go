// campod-accel reads both ADXL345s into JSONL.
//
// Shape, and why:
//
//	capture goroutine        one per process, alternating between the two
//	                         devices, never touching the filesystem
//	pool                     preallocated batches, non-blocking handoff
//	writer goroutine         one per device, owns all blocking I/O
//
// The constraint the whole thing exists to meet: the ADXL345 FIFO is 32 samples,
// which at 3200 Hz is 10 ms of data. Miss that and the part overwrites -- the
// loss happens in silicon before any of our code runs, so no amount of buffering
// downstream can recover it. Everything here is in service of the capture loop
// never being the reason we are late.
//
// There is no fixed poll rate. The previous Python reader woke at 200 Hz and
// drained both devices, which meant a schedule it could fall behind, and it did:
// its median poll interval was 1.20 ms against a 5 ms target, because it was
// permanently in catch-up. Alternating removes the schedule. While one device is
// being drained the other accumulates, so batches arrive naturally fat, and the
// only bound is that a complete cycle finish before the other FIFO overflows --
// 10 ms rather than the 5 ms a fixed poll gave us. The same work, twice the room.
package main

import (
	"fmt"
	"os"
	"os/signal"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
	"syscall"
	"time"
	"unsafe"
)

const schema = 1

// Where the stack file mounts the host's own /etc/hostname. A var rather than a
// const so the test can point it somewhere else; nothing else reassigns it.
var hostHostnamePath = "/etc/host-hostname"

// buildSHA is stamped at link time (-ldflags -X) from the commit the image was
// built from. Recorded in every capture header, because "which reader wrote
// this" is provenance that cannot be reconstructed afterwards -- the file used
// to say only "campod-accel (go)", which identifies the language and nothing
// else. Empty means a local build outside the image.
var buildSHA = ""

func readerID() string {
	if buildSHA == "" {
		return "campod-accel (go, local build)"
	}
	return "campod-accel (go) " + buildSHA
}

type config struct {
	dir string
	// Where per-sensor presence and liveness is published for pod-link to read.
	// Empty disables it, which is what a bench run outside the stack wants: there
	// is no reader there, and /tmp is not the shared tmpfs.
	statusFile  string
	captureFlag string
	node        string
	session     string
	odrHz       int
	rangeG      int
	spiHz       uint32
	poolDepth   int
	syncKiB     int
	sepM        string
}

// envStr returns the default for an UNSET variable but honours an explicitly
// empty one, because empty is a meaningful value here: it switches the status
// file off. os.LookupEnv is the only way to tell those apart.
func envStr(k, def string) string {
	if v, ok := os.LookupEnv(k); ok {
		return v
	}
	return def
}

func envInt(k string, def int) int {
	if v := os.Getenv(k); v != "" {
		if n, err := strconv.Atoi(v); err == nil {
			return n
		}
		fmt.Fprintf(os.Stderr, "accel: %s=%q is not an integer; using %d\n", k, os.Getenv(k), def)
	}
	return def
}

// nodeName is the name of the HOST, not of the container.
//
// os.Hostname() inside a container returns the container ID -- measured on
// campod-se: Config.Hostname was e2e7f038824a while the host was campod-se --
// and it changes on every recreate. So it cannot be the fallback: it would
// scatter one pod's captures across a new directory per container restart,
// which is worse than collecting them under one wrong name.
//
// The stack file bind-mounts the host's /etc/hostname read-only, which makes the
// host the single source of truth and is byte-identical on all four pods. That
// is the point: there is no per-unit value in a shared file to get wrong, which
// is exactly what went wrong before (#272 -- every pod claimed to be campod-sw
// because the shared stack file carried one literal).
//
// os.Hostname stays as a last resort, and outside a container it is correct.
func nodeName() string {
	if b, err := os.ReadFile(hostHostnamePath); err == nil {
		if n := strings.TrimSpace(string(b)); n != "" {
			return n
		}
	}
	h, _ := os.Hostname()
	return h
}

func loadConfig() config {
	c := config{
		dir:        os.Getenv("CAMPOD_ACCEL_DIR"),
		statusFile: envStr("CAMPOD_ACCEL_STATUS_FILE", "/tmp/campod_accel_status"),
		// THE SAME FILE capture.py gates on, so one intent drives both readers and a
		// pod cannot be half-collecting. pod-link writes it from the coordinator's arm
		// state; a person can write it by hand. Empty disables gating and writes
		// continuously, which is what every deployment did before this existed.
		captureFlag: envStr("CAMPOD_ACCEL_CAPTURE_FLAG", "/tmp/campod_capture"),
		node:        os.Getenv("CAMPOD_NODE_NAME"),
		session:     bootID(),
		sepM:        os.Getenv("CAMPOD_ACCEL_SEPARATION_M"),
		odrHz:       envInt("CAMPOD_ACCEL_ODR_HZ", 3200),
		rangeG:      envInt("CAMPOD_ACCEL_RANGE_G", 16),
		spiHz:       uint32(envInt("CAMPOD_ACCEL_SPI_HZ", defaultSPIHz)),
		poolDepth:   envInt("CAMPOD_ACCEL_POOL", 4096),
		syncKiB:     envInt("CAMPOD_ACCEL_SYNC_KIB", syncEveryBytes/1024),
	}
	if c.dir == "" {
		c.dir = "/captures"
	}
	if c.node == "" {
		c.node = nodeName()
	}
	return c
}

// bootID names the session: the camera binary and this accel binary both use
// the boot id to agree on an output path. No fallback mechanism, this is linux
// functionality.

// Baked into the image at build time; a var so the test can point at a temp dir.
var manifestSources = []string{"/etc/container-image", "/etc/fleet-image"}

// copyManifests records what produced this session, in <session>/manifests/.
//
// /etc/container-image is baked in at image build time and carries the commit
// the payload was built from; /etc/fleet-image is baked into the card image.
// Copying both means a capture directory says what wrote it without anyone
// having to ask docker, or correlate against a registry that may have moved on.
//
// Both containers do this and may race, so each file is written to a temp name
// and renamed into place. A missing manifest is logged, not fatal: losing the
// capture would be worse than an unattributed one, and the log says which.
func copyManifests(sessionDir string) {
	out := filepath.Join(sessionDir, "manifests")
	if err := os.MkdirAll(out, 0o755); err != nil {
		fmt.Printf("accel: cannot create %s: %v; this session is unattributed\n", out, err)
		return
	}
	for _, src := range manifestSources {
		body, err := os.ReadFile(src)
		if err != nil {
			fmt.Printf("accel: no %s to record (%v); this session is unattributed\n", src, err)
			continue
		}
		name := filepath.Base(src)
		if m := regexp.MustCompile(`(?m)^FLEET_UNIT="([^"]*)"`).FindSubmatch(body); m != nil {
			name = string(m[1])
		}
		// CreateTemp, not the pid: the camera writes the same manifests from its own
		// container, where it is pid 2 as this is, so a pid-named temp was one file.
		f, err := os.CreateTemp(out, "."+name+".*")
		if err != nil {
			fmt.Printf("accel: cannot create a temp file for %s: %v\n", name, err)
			continue
		}
		tmp := f.Name()
		_, werr := f.Write(body)
		if cerr := f.Close(); werr == nil {
			werr = cerr
		}
		if werr == nil {
			werr = os.Chmod(tmp, 0o644)
		}
		if werr != nil {
			fmt.Printf("accel: cannot write %s: %v\n", tmp, werr)
			os.Remove(tmp)
			continue
		}
		if err := os.Rename(tmp, filepath.Join(out, name)); err != nil {
			fmt.Printf("accel: cannot place %s: %v\n", name, err)
		}
	}
}

func bootID() string {
	b, err := os.ReadFile("/proc/sys/kernel/random/boot_id")
	if err != nil {
		fmt.Fprintf(os.Stderr, "accel: cannot read boot_id: %v\n", err)
		os.Exit(1)
	}
	return strings.TrimSpace(string(b))
}

var devices = []struct{ label, path string }{
	// Chip select IS the identity, and the label names only the chip select:
	// where each part is attached changes between tests and is recorded per
	// flight, not here.
	{"accel1", "/dev/spidev0.0"},
	{"accel2", "/dev/spidev0.1"},
}

const (
	clockRealtime  = 0
	clockMonotonic = 1
	clockBoottime  = 7
)

// How often to emit a clock-pair record. Once a second: CLOCK_MONOTONIC is
// linear, so pairs only have to be dense enough to LOCATE a wall-clock step, not
// to track it. A wall stamp on every batch would be ~15% file growth at 42k
// batches a minute for no extra information.
const clockPairInterval = time.Second

func clockGettime(id uintptr) int64 {
	var ts syscall.Timespec
	_, _, errno := syscall.Syscall(syscall.SYS_CLOCK_GETTIME, id, uintptr(unsafe.Pointer(&ts)), 0)
	if errno != 0 {
		return time.Now().UnixNano()
	}
	return ts.Sec*1e9 + int64(ts.Nsec)
}

// bootNS is CLOCK_BOOTTIME, the clock the camera's SensorTimestamp is on, which
// is what lets a frame and a vibration record be placed on the same timeline.
func bootNS() int64 { return clockGettime(clockBoottime) }
func monoNS() int64 { return clockGettime(clockMonotonic) }
func wallNS() int64 { return clockGettime(clockRealtime) }

type stats struct {
	batches, samples, overruns, drops, readErrs atomic.Int64
	// CLOCK_BOOTTIME of the most recent drain. Atomic because the capture
	// goroutine writes it and the status goroutine reads it; it is what separates
	// "present but producing nothing" from "present and capturing".
	lastSampleNS atomic.Int64
}

func main() {
	if err := run(); err != nil {
		fmt.Fprintf(os.Stderr, "accel: %v\n", err)
		os.Exit(1)
	}
}

type live struct {
	s      *sensor
	pool   *pool
	st     *stats
	lastNS int64
	count  int64
}

// writeLoop drains p.filled until it closes, counting every batch and writing only the
// ones the capture intent says to write.
//
// Its own function so the gate is testable. It was an anonymous goroutine, which is why
// the gate shipped with no test that it gates -- ungating the write passed every test in
// the package.
func writeLoop(p *pool, w *writer, st *stats, in *intent) {
	nextClock := time.Now()
	nextDurable := time.Now().Add(durableInterval)
	wasWriting := false
	for b := range p.filled {
		// A clock-pair record, on this goroutine rather than the capture
		// loop, which must do nothing but drain.
		//
		// The pod has no RTC and, until something disciplines it, no
		// honest wall clock. docs/flight-data-interpretation.md has the
		// rule: join on monotonic and repair wall stamps from it, never
		// key a join on a wall timestamp. That needs BOTH clocks in the
		// file -- the coordinator's capture sidecars carry monotonic_ns
		// and wall_clock_unix for exactly this reason, and this reader
		// carried only monotonic, so a step was undetectable in its own
		// data.
		//
		// A step is what happens when time service arrives: measured on
		// the coordinator at +184.288 s at monotonic 69.5 s. In the field
		// with nothing to sync against there is no step at all and the
		// clock is simply wrong for the whole flight -- so the ABSENCE of
		// a divergence here is not evidence the clock is right.
		//
		// A stream rather than a trailer, because the session's ending
		// signal is a battery yank: a summary written at close would be
		// missing exactly when it is needed.
		// Gated with the batches: a clock pair is only meaningful beside the
		// samples it dates, and a file of nothing but clk records would be a
		// session that looks like it captured.
		if now := time.Now(); in.writing.Load() && !now.Before(nextClock) {
			nextClock = now.Add(clockPairInterval)
			if err := w.record(map[string]any{
				"t": "clk", "boot_ns": bootNS(), "mono_ns": monoNS(), "wall_ns": wallNS(),
			}); err != nil {
				fmt.Fprintf(os.Stderr, "accel: write clk: %v\n", err)
			}
		}
		// COUNTED WHETHER OR NOT IT IS WRITTEN. The sensors are read and
		// tallied continuously; only the card write is gated. So `samples`
		// and `batches` in the status document say the part is alive and at
		// what rate even while a pod sits disarmed, and a quiet pod reads
		// differently from a dead accelerometer.
		st.samples.Add(int64(b.N))
		st.batches.Add(1)
		if in.writing.Load() {
			rec := map[string]any{
				"t": "b", "i": st.samples.Load(), "boot_ns": b.BootNS, "mono_ns": b.MonoNS,
				"drain_ns": b.DrainNS, "gap_ns": b.GapNS,
				"n": b.N, "ovr": b.Ovr, "dropped_samples": b.DroppedSamples, "errs": b.Errs,
				"x": b.X, "y": b.Y, "z": b.Z,
			}
			if err := w.record(rec); err != nil {
				fmt.Fprintf(os.Stderr, "accel: write: %v\n", err)
			}
		}
		p.recycle(b)
		// Durable every durableInterval while writing, and once at disarm so what
		// the window wrote is on the card before anyone pulls power.
		writing := in.writing.Load()
		now := time.Now()
		if (writing && !now.Before(nextDurable)) || (wasWriting && !writing) {
			nextDurable = now.Add(durableInterval)
			if err := w.durable(); err != nil {
				fmt.Fprintf(os.Stderr, "accel: fsync: %v\n", err)
			}
		}
		wasWriting = writing
	}
}

func run() error {
	c := loadConfig()
	stop := make(chan os.Signal, 1)
	signal.Notify(stop, syscall.SIGINT, syscall.SIGTERM)

	// Read once before anything can write, so the first batch is gated correctly rather
	// than slipping through while a goroutine catches up.
	in := newIntent(c.captureFlag)
	intentDone := make(chan struct{})

	sessionDir := filepath.Join(c.dir, c.node, c.session)
	if err := os.MkdirAll(sessionDir, 0o755); err != nil {
		return err
	}
	copyManifests(sessionDir)
	fmt.Printf("accel: session %s -> %s\n", c.session, sessionDir)

	var lives []*live
	var writers []*writer
	var wg sync.WaitGroup
	// What did NOT come up, and why. Carried rather than only printed, so the
	// status file can report a chip select that answered nothing instead of
	// silently describing a two-sensor pod as a one-sensor pod.
	var absent []*deviceStatus
	selfTests := map[string]string{}

	for _, d := range devices {
		bus, err := openSPI(d.path, 3, c.spiHz) // mode 3
		if err != nil {
			fmt.Printf("accel: %s (%s): %v; skipping\n", d.label, d.path, err)
			absent = append(absent, absentDevice(d.label, err))
			continue
		}
		s := newSensor(d.label, d.path, bus, c.odrHz, c.rangeG)
		if err := s.probe(); err != nil {
			fmt.Printf("accel: %v; skipping\n", err)
			absent = append(absent, absentDevice(d.label, err))
			bus.Close()
			continue
		}
		if err := s.configure(); err != nil {
			return fmt.Errorf("%s: configure: %w", d.label, err)
		}
		stRes, err := s.selfTest()
		if err != nil {
			return fmt.Errorf("%s: self-test: %w", d.label, err)
		}
		selfTests[d.label] = map[bool]string{true: "pass", false: "fail"}[stRes.AllPass]
		fmt.Printf("accel: %s: DEVID ok, self-test %s (x=%+.2fg y=%+.2fg z=%+.2fg)\n",
			d.label, map[bool]string{true: "PASS", false: "FAIL"}[stRes.AllPass],
			stRes.DeltaG["x"], stRes.DeltaG["y"], stRes.DeltaG["z"])

		hdr := map[string]any{
			"schema": schema, "type": "header", "node": c.node, "session": c.session,
			"label": d.label, "device": d.path, "devid": devIDExpected,
			"odr_hz_nominal": c.odrHz, "range_g": c.rangeG, "full_res": true,
			"scale_mg_per_lsb": scaleMgPerLSB, "spi_hz": c.spiHz,
			"pool_depth":   c.poolDepth,
			"reader":       readerID(),
			"build_sha":    buildSHA,
			"self_test":    stRes,
			"separation_m": c.sepM,
			"started_utc":  time.Now().UTC().Format("2006-01-02T15:04:05.000000Z"),
			"note": "Samples are raw LSB counts, not g. There is NO fixed poll rate " +
				"and no fill threshold: the reader alternates between devices and takes " +
				"whatever each has, so batch spacing and size vary by design. Each batch carries drain_ns (how long " +
				"the read took) and gap_ns (since this device's previous drain), which is " +
				"what bounds how much the FIFO could have discarded. A SHORT READ IS NORMAL: " +
				"the mean batch is 2-3 samples into a 32-deep FIFO, so n < 32 describes almost " +
				"every batch and means nothing on its own. DO NOT CLASSIFY ON ovr: it is only " +
				"read when the FIFO came back full, and is false by construction on a short " +
				"batch. To find a hole, compare gap_ns against the FIFO fill time (32 / the " +
				"FITTED rate, ~10 ms here); to attribute one, difference the cumulative " +
				"counters across it -- dropped_samples rising means the batch pool was empty and " +
				"that many samples were drained and discarded, errs rising means the SPI read " +
				"failed, and neither rising means the device had nothing to give. IT IS A " +
				"SAMPLE COUNT, not a count of events: a field whose units a reader has to " +
				"guess is worse than no field, and this one was guessed wrong twice. " +
				"dropped_samples is also the ONLY thing here that sees loss spread one sample " +
				"at a time: such a drop extends the next gap_ns by about 0.3 ms against a " +
				"0.5 ms median, so no gap threshold can find it however much there is. " +
				"RECORD TYPES: filter on \"t\" -- \"b\" is a sample batch, \"clk\" is a " +
				"clock-pair (boot_ns, mono_ns, wall_ns) emitted about once a second. " +
				"This pod has no RTC, so join on monotonic and repair wall stamps " +
				"from it; the clk stream is what locates a wall-clock step. Absence " +
				"of a step does NOT mean the wall clock is right -- with nothing to " +
				"sync against there is no step and it is wrong throughout.",
		}
		w, err := newWriter(filepath.Join(sessionDir, "accel-"+d.label+".jsonl"), hdr, int64(c.syncKiB)*1024)
		if err != nil {
			return err
		}
		writers = append(writers, w)

		p := newPool(c.poolDepth)
		st := &stats{}
		lv := &live{s: s, pool: p, st: st}
		lives = append(lives, lv)

		wg.Add(1)
		go func(p *pool, w *writer, st *stats) {
			defer wg.Done()
			writeLoop(p, w, st, in)
		}(p, w, st)
	}

	sw := &statusWriter{
		path: c.statusFile, session: c.session, reader: readerID(),
		lives: lives, selfTests: selfTests, absent: absent,
	}
	statusDone := make(chan struct{})

	if len(lives) == 0 {
		// Write it ONCE before giving up. Both chip selects answering nothing is
		// precisely the state worth getting off the vehicle, and exiting silently
		// leaves the pod's only account of it in a container log nobody can reach
		// from the bus. The document says which ends were tried and what came back;
		// its as_of then stops advancing, which is what a dead reader looks like.
		if c.statusFile != "" {
			if err := sw.write(bootNS()); err != nil {
				fmt.Fprintf(os.Stderr, "accel: cannot write status to %s: %v\n", c.statusFile, err)
			}
		}
		return fmt.Errorf("no ADXL345 answered on either chip select; " +
			"check dtparam=spi=on and the wiring")
	}

	if c.statusFile != "" {
		go sw.loop(statusDone)
	}
	if c.captureFlag != "" {
		go in.poll(intentDone)
	}
	gate := c.captureFlag
	if gate == "" {
		gate = "none -- writing continuously"
	}
	fmt.Printf("accel: logging %d device(s) odr=%d range=+/-%dg spi=%d pool=%d gate=%s writing=%v\n",
		len(lives), c.odrHz, c.rangeG, c.spiHz, c.poolDepth, gate, in.writing.Load())

	capture(lives, c, stop)
	close(statusDone)
	close(intentDone)

	for _, lv := range lives {
		close(lv.pool.filled)
	}
	wg.Wait()
	for _, w := range writers {
		if err := w.Close(); err != nil {
			fmt.Fprintf(os.Stderr, "accel: close: %v\n", err)
		}
	}
	for _, lv := range lives {
		// lv.s.label, not devices[i].label: a chip select that did not come up is
		// absent from `lives`, so the indices stop corresponding and a one-sensor
		// session reported the surviving device's counters under the missing
		// device's name. The sensor has carried its own label all along.
		fmt.Printf("accel: %s: %d samples in %d batches, %d overruns, %d dropped batches, %d read errors\n",
			lv.s.label, lv.st.samples.Load(), lv.st.batches.Load(),
			lv.st.overruns.Load(), lv.pool.droppedSamples.Load(), lv.st.readErrs.Load())
		lv.s.bus.Close()
	}
	return nil
}

// capture alternates between devices until told to stop, draining whatever each
// one has rather than waiting for it to accumulate.
//
// The first version of this waited for a fill threshold of 16 entries, and that
// was the bug. Measured on campod-se: after draining both devices their FIFOs are
// near-empty, so neither met the threshold, so the loop slept the 5 ms it takes to
// reach 16 -- and then the two drains took 6.6 ms more. A 12 ms cycle against a
// FIFO that fills in 10 ms, so 16 samples arrived during the sleep and 21 more
// during the drains: 37 into a 32-deep FIFO, overflowing every single cycle. 99%
// of batches came back flagged and 14% of samples were lost.
//
// There was never anything to gain by waiting, either. Per-sample cost is fixed
// PER TRANSACTION, not per drain -- the part requires a complete read of
// DATAX0..DATAZ1 to pop one entry, so 32 entries is 32 transactions however they
// are packaged. Draining 4 costs about the same per sample as draining 32.
//
// So: take what is there, every time. The only sleep is one sample period when
// BOTH devices came back empty, which cannot delay work that exists and stops the
// loop reading FIFO_STATUS thousands of times a second to be told "nothing yet".
func capture(lives []*live, c config, stop <-chan os.Signal) {
	perSample := time.Duration(float64(time.Second) / float64(c.odrHz))

	for {
		select {
		case <-stop:
			fmt.Println("accel: stop requested")
			return
		default:
		}

		idle := true
		for _, lv := range lives {
			n, ovr, err := lv.s.entries()
			if err != nil {
				lv.st.readErrs.Add(1)
				continue
			}
			if n == 0 {
				continue
			}
			idle = false
			if ovr {
				lv.st.overruns.Add(1)
			}
			b := lv.pool.get()
			if b == nil {
				// Writer is behind. Drain anyway so the FIFO does not carry the
				// backlog into the next cycle, but discard rather than stall.
				//
				// Counted HERE, in samples, because this is the only place that knows
				// n. It reaches the stream as `dropped_samples` on the next batch that
				// does get through. n >= 1 always: the n == 0 case returned above.
				lv.pool.droppedSamples.Add(int64(n))
				_ = lv.s.drain(n, &Batch{X: make([]int16, 0, fifoDepth),
					Y: make([]int16, 0, fifoDepth), Z: make([]int16, 0, fifoDepth)})
				continue
			}
			t0 := bootNS()
			b.BootNS = t0
			b.MonoNS = monoNS()
			b.Ovr = ovr
			b.DroppedSamples = lv.pool.droppedSamples.Load()
			b.Errs = lv.st.readErrs.Load()
			if lv.lastNS != 0 {
				b.GapNS = t0 - lv.lastNS
			}
			lv.lastNS = t0
			if err := lv.s.drain(n, b); err != nil {
				lv.st.readErrs.Add(1)
				lv.pool.recycle(b)
				continue
			}
			b.DrainNS = bootNS() - t0
			lv.st.lastSampleNS.Store(t0)
			lv.pool.put(b)
		}

		if idle {
			time.Sleep(perSample)
		}
	}
}
