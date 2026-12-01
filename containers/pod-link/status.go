package main

// What a pod says about itself.
//
// One document, retained, so a late subscriber -- a front panel that just booted,
// a ground screen on reconnect -- gets the whole current picture in one subscribe
// with nothing to assemble from a stream it missed.
//
// It carries BOTH the desired state and the observed state. That is what makes
// "did it take" a single read: no cross-referencing two topics, no inferring
// success from the absence of an error. If they disagree, either the pod is
// mid-transition or the errors list says why it cannot get there.
//
// It also carries, verbatim, the documents the two capture processes write. This
// process deliberately does not parse them: adding a field to capture.py's status
// must not require a matching change here, and a schema repeated in two languages
// is a schema that drifts. The only thing checked is that each is valid JSON,
// because embedding a malformed fragment would take the whole document down with
// it.
//
// EVERY CLOCK IN HERE IS SECONDS SINCE BOOT. The pod has no RTC, so its wall clock
// is wrong by an unknown amount until time service arrives and then steps -- and
// nothing in a document can say which side of that step it was written on. The
// camera's monotonic, the accel's boot_ns and this process's uptime are all the
// same family and can be differenced against each other; a wall stamp could not.
// A consumer that wants absolute time gets it from the coordinator, which is the
// machine with an upstream.

import (
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
	"syscall"
	"time"
)

// podStatus is the published shape. Field names are the contract; see
// docs/pod-bus.md.
type podStatus struct {
	// State is liveness, and "gone" is published by the broker as our will when
	// the connection drops. Without it, absence and silence look identical.
	State string `json:"state"`
	Node  string `json:"node"`
	Build string `json:"build,omitempty"`
	// AsOfBootS is this document's age, as seconds since boot. A document whose
	// as_of stops advancing is a dead publisher, which is a different fault from
	// anything it reports inside.
	AsOfBootS float64 `json:"as_of_boot_s"`

	// Observed.
	Capture bool   `json:"capture"`
	Stack   string `json:"stack"`
	// Nil unless the container inits were actually counted, which happens only when
	// there is a stack desire to reconcile against. Absent means nobody looked.
	StackInits *int   `json:"stack_inits,omitempty"`
	Radio      string `json:"radio"`
	// Per-container state, for the containers somebody has expressed a desire about.
	// Only those: listing every container would mean an inspect per container per
	// pass for answers nobody asked for.
	Services map[string]string `json:"services,omitempty"`

	// What this pod was last told to be. Present only for concerns somebody has
	// actually published a desire for.
	Desired map[string]string `json:"desired,omitempty"`

	// The last capture intent AS RECEIVED, verbatim, with the time it arrived and
	// what went wrong if anything. Verbatim because the failure worth catching is a
	// payload the pod read differently than its publisher meant -- which is not
	// visible if the pod only reports its own interpretation.
	LastIntent        string  `json:"last_intent,omitempty"`
	LastIntentAtBootS float64 `json:"last_intent_at_boot_s,omitempty"`
	LastIntentError   string  `json:"last_intent_error,omitempty"`

	// The last quiesce: when it was asked for, what it stopped, and what was still up
	// if anything. Same shape and same reason as last_intent above -- a caller that
	// just published one reads this to learn it finished, instead of guessing from a
	// timeout.
	LastQuiesceAtBootS float64 `json:"last_quiesce_at_boot_s,omitempty"`
	LastQuiesceUnits   string  `json:"last_quiesce_units,omitempty"`
	LastQuiesceError   string  `json:"last_quiesce_error,omitempty"`

	DataFreeBytes int64 `json:"data_free_bytes,omitempty"`

	// WHAT THIS PROCESS ITSELF COSTS, reported by the process in question.
	//
	// There is no evidence anything fits in this board's margin, and that includes
	// this. Asserting it is cheap would be the same mistake as asserting the docker
	// CLI was: resident set and major faults are the two numbers that decide it, and
	// both are two fields of /proc/self/stat(m) away. So they are published rather
	// than argued about, and a run can subtract them from the margin it measured.
	//
	// MajorFaults is the load-bearing one. It counts pages this process had to read
	// back from the card -- so a non-zero and growing count is this process being
	// paged out between wake-ups and faulting back in, which is exactly the mechanism
	// that would make delivering "start capturing" cost the camera its residency.
	// Zero and staying zero is the evidence that is not happening.
	SelfRSSBytes    int64 `json:"self_rss_bytes,omitempty"`
	SelfMajorFaults int64 `json:"self_major_faults,omitempty"`

	// WHAT THE CARD IS DOING: read and write rate over the window since the previous pass,
	// and the 1-minute load average. A stop leaves the box reading the card hard for a
	// while after its units are out (analysis/pi-zero-unresponsiveness-experiments.md,
	// E8); the read rate falling back is when it has settled. Pointers, because a rate of
	// zero is a reading. Absent on the first pass of a boot, which has no window yet.
	CardReadBytesPerS  *float64 `json:"card_read_bytes_per_s,omitempty"`
	CardWriteBytesPerS *float64 `json:"card_write_bytes_per_s,omitempty"`
	CardWindowS        float64  `json:"card_window_s,omitempty"`
	Load1              *float64 `json:"load1,omitempty"`

	// WILL ARMING THIS POD WORK: every sensor it detected is ready -- the camera's own
	// `ready`, warm, synced and settled, which the camera decides -- AND chrony on the
	// 1 Hz (`rtc.pps_selected`), without which a synced camera is synced to its own clock.
	// A sensor that was not detected is left out. See podReady.
	//
	// COMBINED HERE because this is the process holding both documents. The readers are
	// the coordinator's front panel (128 px, someone in a field with no network deciding
	// whether to arm) and the fleet-control table, and two readers each assembling their
	// own answer is how they come to disagree -- which is exactly what happened before
	// #577. The panel's per-subsystem letters come from the documents below; this is the
	// verdict those letters explain.
	//
	// Absent on a pod with no detected sensor: the coordinator publishes neither document,
	// and a bare `true` there would assert something nobody measured.
	Ready *bool `json:"ready,omitempty"`

	// The capture processes' own documents, passed through untouched.
	Camera json.RawMessage `json:"camera,omitempty"`
	Accel  json.RawMessage `json:"accel,omitempty"`

	// The router's FC-link document (#669), coordinator only: when it last heard an FC
	// heartbeat, in the same seconds-since-boot as AsOfBootS, so a reader differences
	// the two. Absent when the file is missing or from an earlier boot -- see thisBootDoc.
	FC json.RawMessage `json:"fc,omitempty"`

	// The clock: `edge`, whether the 1 Hz is arriving, and `pps_selected`, whether chrony
	// is on it, which this process asks chronyd (clockDoc). On the coordinator they sit in
	// coord-rtc feed's document, which sets `edge` and carries the DS3234's `state` --
	// no_response, reset or ok -- read off the chip every feed pass whether or not the
	// 1 Hz arrived; a feed document from an earlier boot is dropped, as for FC. On a
	// campod `edge` is read here as well.
	RTC json.RawMessage `json:"rtc,omitempty"`

	// Why the pod is not in the state it was asked for. A refused polkit
	// authorisation and an unmounted D-Bus socket both land here rather than in a
	// log nobody can reach from the bus.
	Errors []string `json:"errors,omitempty"`
}

// uptimeS is seconds since boot, from /proc/uptime.
//
// Go's time package has no CLOCK_MONOTONIC read that is comparable across
// processes -- time.Since measures from an arbitrary start. /proc/uptime is the
// same clock capture.py stamps with time.monotonic(), so the three documents in
// this status share one timeline.
func uptimeS() float64 {
	body, err := os.ReadFile(filepath.Join(procRoot, "uptime"))
	if err != nil {
		return 0
	}
	first, _, _ := strings.Cut(strings.TrimSpace(string(body)), " ")
	v, err := strconv.ParseFloat(first, 64)
	if err != nil {
		return 0
	}
	return v
}

// freeBytes is what a writer can actually use at path.
//
// Bavail, not Bfree: the difference is the filesystem's own reserve, which is not
// ours to fill. The number is here because a card that fills does not present as
// a disk error -- it presents as a pod that cannot capture and stops answering,
// which has invited several wrong explanations. It fills in about 4.2 hours and
// nothing caps it, so "this pod cannot hold another flight" is worth saying before
// the flight rather than diagnosing after it.
func freeBytes(path string) (int64, error) {
	var st syscall.Statfs_t
	if err := syscall.Statfs(path, &st); err != nil {
		return 0, fmt.Errorf("statfs %s: %w", path, err)
	}
	return int64(st.Bavail) * int64(st.Bsize), nil
}

// selfCost is this process's resident set and cumulative major-fault count.
//
// /proc/self/statm field 2 is resident pages; /proc/self/stat field 12 is majflt.
// Two small reads of in-memory files, no allocation beyond the slices, and it answers
// the only question that matters about whether this process belongs on the board.
func selfCost() (rssBytes, majorFaults int64) {
	if body, err := os.ReadFile(filepath.Join(procRoot, "self", "statm")); err == nil {
		if f := strings.Fields(string(body)); len(f) > 1 {
			if pages, err := strconv.ParseInt(f[1], 10, 64); err == nil {
				rssBytes = pages * int64(os.Getpagesize())
			}
		}
	}
	// Field 12 of /proc/self/stat, 1-indexed, is majflt. comm (field 2) can contain
	// spaces inside parentheses, so count fields after the closing paren rather than
	// splitting the whole line.
	if body, err := os.ReadFile(filepath.Join(procRoot, "self", "stat")); err == nil {
		if i := strings.LastIndexByte(string(body), ')'); i >= 0 {
			f := strings.Fields(string(body)[i+1:])
			// After the paren the next field is state (3), so majflt (12) is index 9.
			if len(f) > 9 {
				majorFaults, _ = strconv.ParseInt(f[9], 10, 64)
			}
		}
	}
	return rssBytes, majorFaults
}

// The card. mmcblk0 on every Pi in the fleet.
const cardDevice = "mmcblk0"

// cardSample is the card's cumulative sector counts at one instant.
type cardSample struct {
	at            time.Time
	read, written int64
}

// lastCard is the previous pass's sample. Guarded: a quiesce publishes a status out of
// band, so two goroutines can reach cardRates.
var lastCard struct {
	sync.Mutex
	s  cardSample
	ok bool
}

// cardSectors reads the card's sectors read and written from /proc/diskstats, which is
// kernel memory: no card I/O to read it. Sectors are 512 bytes whatever the device's.
func cardSectors() (read, written int64, ok bool) {
	body, err := os.ReadFile(filepath.Join(procRoot, "diskstats"))
	if err != nil {
		return 0, 0, false
	}
	for _, line := range strings.Split(string(body), "\n") {
		f := strings.Fields(line)
		// major minor name reads merged SECTORS_READ ms writes merged SECTORS_WRITTEN ...
		if len(f) < 10 || f[2] != cardDevice {
			continue
		}
		r, err1 := strconv.ParseInt(f[5], 10, 64)
		w, err2 := strconv.ParseInt(f[9], 10, 64)
		return r, w, err1 == nil && err2 == nil
	}
	return 0, 0, false
}

// cardRates is the card's read and write bytes per second since the previous call, and the
// window that covers. ok is false on the first call and when the counters cannot be read.
func cardRates(now time.Time) (readBps, writeBps, windowS float64, ok bool) {
	r, w, read := cardSectors()
	if !read {
		return 0, 0, 0, false
	}
	lastCard.Lock()
	defer lastCard.Unlock()
	prev, had := lastCard.s, lastCard.ok
	lastCard.s, lastCard.ok = cardSample{at: now, read: r, written: w}, true
	windowS = now.Sub(prev.at).Seconds()
	if !had || windowS <= 0 || r < prev.read || w < prev.written {
		return 0, 0, 0, false
	}
	return float64(r-prev.read) * 512 / windowS, float64(w-prev.written) * 512 / windowS, windowS, true
}

// load1 is the 1-minute load average from /proc/loadavg.
func load1() (float64, bool) {
	body, err := os.ReadFile(filepath.Join(procRoot, "loadavg"))
	if err != nil {
		return 0, false
	}
	f := strings.Fields(string(body))
	if len(f) == 0 {
		return 0, false
	}
	v, err := strconv.ParseFloat(f[0], 64)
	return v, err == nil
}

// passThrough reads one of the capture processes' status documents.
//
// Absent is not an error worth reporting: a stack running only the camera has no
// accel document, and a bench run has neither. Present-but-malformed IS worth
// reporting, because it means a writer is broken rather than absent.
func passThrough(path string) (json.RawMessage, error) {
	if path == "" {
		return nil, nil
	}
	body, err := os.ReadFile(path)
	if err != nil {
		if os.IsNotExist(err) {
			return nil, nil
		}
		return nil, fmt.Errorf("reading %s: %w", path, err)
	}
	if !json.Valid(body) {
		return nil, fmt.Errorf("%s is not valid JSON (%d bytes)", path, len(body))
	}
	return json.RawMessage(body), nil
}

// thisBootDoc passes a document through only if its `boot_id` is this boot's. Used for
// the router's FC-link document (#669) and coord-rtc's chip state.
//
// Both files live on the card and carry times in seconds since THEIR boot, so last
// boot's document read against this boot's uptime would show a heartbeat, or a chip
// reading, at a plausible-looking age. Their writers rewrite them at startup; a writer
// that never started this boot leaves the old one, and that must read as nothing, not as
// an old answer.
func thisBootDoc(path string) (json.RawMessage, error) {
	body, err := passThrough(path)
	if body == nil || err != nil {
		return nil, err
	}
	var doc struct {
		BootID string `json:"boot_id"`
	}
	if err := json.Unmarshal(body, &doc); err != nil {
		return nil, fmt.Errorf("%s: %w", path, err)
	}
	ours, err := os.ReadFile(filepath.Join(procRoot, "sys", "kernel", "random", "boot_id"))
	if err != nil {
		return nil, fmt.Errorf("reading boot id: %w", err)
	}
	if doc.BootID != strings.TrimSpace(string(ours)) {
		return nil, nil
	}
	return body, nil
}

// podReady answers "will arming this pod work" from the documents it publishes.
//
// Ready when every sensor the pod DETECTED is ready -- the camera's own `ready`, and the
// accelerometers, which are ready by being detected -- and chrony is on the 1 Hz. A sensor
// that was not detected is left out rather than holding the pod back: a camera reporting
// `camera: absent`, an accelerometer listed `present: false`. The panel still shows those
// as missing letters; this is only the verdict. A pod with no detected sensor has nothing
// to arm and gets no answer -- see podStatus.Ready.
//
// READ, NOT RE-DERIVED, for the camera: `camera.ready` is warm AND synced AND settled and
// the camera decides it (#577). This adds the clock, which the camera cannot see:
// libcamera's sync aligns wall clocks, so a pod whose chrony is on NTP alone reports synced
// while hundreds of milliseconds off.
//
// A document that will not parse, or no clock document, is NOT ready: that is a writer
// that is broken, not a sensor that is not fitted.
func podReady(camera, accel, rtc json.RawMessage) *bool {
	ready, detected := true, false
	if camera != nil {
		var cam struct {
			Camera string `json:"camera"`
			Ready  bool   `json:"ready"`
		}
		if err := json.Unmarshal(camera, &cam); err != nil {
			ready, detected = false, true
		} else if cam.Camera != "absent" {
			detected = true
			ready = ready && cam.Ready
		}
	}
	if accel != nil {
		var acc struct {
			Devices []struct {
				Present bool `json:"present"`
			} `json:"devices"`
		}
		if err := json.Unmarshal(accel, &acc); err != nil {
			ready, detected = false, true
		} else {
			for _, d := range acc.Devices {
				detected = detected || d.Present
			}
		}
	}
	if !detected {
		return nil
	}
	var clock struct {
		PPSSelected *bool `json:"pps_selected"`
	}
	if rtc == nil || json.Unmarshal(rtc, &clock) != nil || clock.PPSSelected == nil || !*clock.PPSSelected {
		ready = false
	}
	return &ready
}
