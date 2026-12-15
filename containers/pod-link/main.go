// pod-link carries capture intent from the coordinator to the campods.
//
// One binary, two roles, selected by POD_LINK_ROLE:
//
//	publisher (coordinator)  additionally watches the arm file the MAVLink router
//	                         already writes and publishes it as capture intent
//	subscriber (campod)      additionally writes the capture flag capture.py reads
//
// BOTH roles reconcile the states a device can be told to be in -- services, stack,
// radio -- and both publish what they actually are. The role selects only the two
// lines above. The coordinator wants this too: pulling an FC log needs
// coordinator-mavlink to let go of /dev/ttyAMA0, and per-service control is how that
// is expressed without taking down the broker that carries the instruction.
//
// A LIMITED VOCABULARY IS THE POINT. The aim is a small resident foothold that stays
// in RAM and answers predictably, in place of an ssh session that can do anything.
//
// WHY A RESIDENT PROCESS. On a campod, invoking a binary is the expensive
// operation: the docker CLI faults in ~71 MiB of mapped text on a 417 MiB board
// with no swap, evicting page cache that then refaults off a ~20 MiB/s card.
// Measured, `docker ps` 2.1-22.0 s with capture running against 136-223 ms
// without. A process already in memory that receives a packet and writes a file
// costs none of that, which is the whole reason this is not an ssh command.
//
// WHY A FILE AND NOT A SIGNAL. The state being carried is "keep running but stop
// retrieving", which no signal expresses. The camera must stay started: its
// buffers are 99.6 MiB of a 128 MiB CMA reservation, so a second set cannot be
// allocated even transiently and anything that stops the camera re-pays a ~90 s
// import. capture.py reads the flag once per tick; this writes it.
//
// WHY ONE PROCESS WITH TWO ROLES. Footprint. A campod has one of these, not one
// per concern, and the roles share a connection, a reconnect policy and a status
// topic. New concerns become new handlers inside it rather than new processes.
package main

import (
	"encoding/json"
	"fmt"
	"os"
	"os/signal"
	"path/filepath"
	"runtime"
	"runtime/debug"
	"strconv"
	"strings"
	"sync"
	"syscall"
	"time"

	mqtt "github.com/eclipse/paho.mqtt.golang"
)

// buildSHA is stamped at link time, as campod-accel does, so a device can say
// which build is carrying its intent.
var buildSHA = ""

const (
	// Capture intent, retained. RETAINED IS LOAD-BEARING: a pod whose connection
	// blips mid-flight gets the current intent on reconnect rather than sitting
	// idle until the next change. The broker holds the last value; a subscriber
	// that arrives late is not a subscriber that missed the flight.
	topicIntent = "rekon/capture/intent"
	// Per-pod status, retained, so the coordinator sees every pod's last word
	// without waiting for the next heartbeat.
	topicStatusFmt = "rekon/pod/%s/status"
	// Per-pod desired state, retained, one topic per concern. Subscribed as a
	// subtree and dispatched on the remainder, so a new concern is a new case rather
	// than a new subscription -- `service/<container>` uses that second level.
	//
	// PER POD, where intent is fleet-wide, and the asymmetry has a reason: capture
	// intent is a property of the VEHICLE (it armed, so every pod should be
	// collecting), while stack and radio are bench operations on one device at a
	// time. Four publishes is the cost of stopping four pods, which is nothing.
	topicDesiredFmt = "rekon/pod/%s/desired/"
	// Reboot. NOT RETAINED, and that is load-bearing -- see reconcile.go. A
	// retained reboot request is a boot loop.
	topicRebootFmt = "rekon/pod/%s/reboot"
	// Quiesce: stop the collection containers so something else can run without
	// risking a paging storm. NOT RETAINED, for the same reason reboot is not -- a
	// retained quiesce would stop collection again on every boot, which is a device
	// that silently never collects.
	//
	// AN ACTION, NOT A DESIRED STATE, and that is why it is not under desired/. The
	// state afterwards is "collection is off until something starts it", which is
	// what `coord start` and a power cycle already mean. Nothing here reconciles it
	// back on.
	topicQuiesceFmt = "rekon/pod/%s/quiesce"
)

// topicFor is per node, deliberately. One shared status topic would mean the last
// pod to publish is the only one the coordinator can see, and "which pods are
// ready" is the question this exists to answer.
func topicFor(node string) string { return fmt.Sprintf(topicStatusFmt, node) }

// desiredPrefix is the per-pod desired-state prefix; concern() recovers the last
// segment of a received topic.
func desiredPrefix(node string) string { return fmt.Sprintf(topicDesiredFmt, node) }
func rebootTopic(node string) string   { return fmt.Sprintf(topicRebootFmt, node) }
func quiesceTopic(node string) string  { return fmt.Sprintf(topicQuiesceFmt, node) }

// concern is the part of a desired-state topic that says what is being asked for --
// "radio", "stack", or "service/<container>". Returns "" for a topic that is not
// under this pod's prefix at all.
func concern(node, topic string) string {
	prefix := desiredPrefix(node)
	if !strings.HasPrefix(topic, prefix) {
		return ""
	}
	return strings.TrimPrefix(topic, prefix)
}

type config struct {
	role   string
	broker string
	node   string
	// publisher: what to watch. Capture is on while any of these reads true: the FC's
	// collect file (the router, from the mission's markers) and the bench's own
	// (coordinator#970). Not the armed flag.
	collectFiles []string
	flagFile     string // subscriber: what to write
	period       time.Duration
	// Where the two capture processes publish their own state, for pass-through.
	cameraStatusFile string
	accelStatusFile  string
	// The router's FC-link document (#669). Empty on a campod, which has no FC.
	fcLinkFile string
	// coord-rtc feed's chip document, coordinator only. Empty on a campod, which has no
	// chip.
	rtcStatusFile string
	// The 1 Hz's kernel timestamp, read here for `rtc.edge` where nothing else watches
	// the pulse: a campod. Empty on the coordinator, whose feed reports `edge`.
	ppsAssertFile string
	// chronyd's command port, asked for `rtc.pps_selected` on both roles.
	chronyAddr string
	// Whose free space is reported. The captures mount, read-only.
	dataDir string

	// How often the subscriber reconciles and republishes. Separate from `period`
	// and slower by default: intent has to be fast because it sets the arm-to-first
	// -frame latency, while nothing is waiting on a status refresh. Each pass is a
	// /proc walk, two small tmpfs reads, a statfs and a D-Bus property read -- all
	// in-memory, no forks, no page cache -- but the board this runs on is one where
	// that distinction is the difference between 136 ms and 22 s.
	statusPeriod time.Duration
}

func env(k, def string) string {
	if v := os.Getenv(k); v != "" {
		return v
	}
	return def
}

func loadConfig() (config, error) {
	c := config{
		role:         env("POD_LINK_ROLE", ""),
		broker:       env("POD_LINK_BROKER", "tcp://10.55.0.1:1883"),
		node:         nodeName(),
		collectFiles: strings.Split(env("POD_LINK_COLLECT_FILES", "/tmp/fc_collect,/tmp/bench_collect"), ","),
		flagFile:     env("POD_LINK_FLAG_FILE", "/tmp/campod_capture"),

		cameraStatusFile: env("POD_LINK_CAMERA_STATUS_FILE", "/tmp/campod_camera_status"),
		accelStatusFile:  env("POD_LINK_ACCEL_STATUS_FILE", "/tmp/campod_accel_status"),
		fcLinkFile:       env("POD_LINK_FC_LINK_FILE", ""),
		rtcStatusFile:    env("POD_LINK_RTC_STATUS_FILE", ""),
		ppsAssertFile:    env("POD_LINK_PPS_ASSERT_FILE", ""),
		chronyAddr:       env("POD_LINK_CHRONY_ADDR", "127.0.0.1:323"),
		dataDir:          env("POD_LINK_DATA_DIR", "/captures"),
	}
	secs, err := strconv.Atoi(env("POD_LINK_PERIOD_S", "2"))
	if err != nil || secs < 1 {
		return c, fmt.Errorf("POD_LINK_PERIOD_S=%q is not a positive integer", os.Getenv("POD_LINK_PERIOD_S"))
	}
	c.period = time.Duration(secs) * time.Second
	// SLOW BY DEFAULT. In flight nothing reads this, and every wake-up is a chance to
	// fault pages back in on a box where the camera's residency is the thing being
	// protected. A bench operator who is actually watching raises it through
	// `desired/status_period`; see docs/pod-bus.md.
	statusSecs, err := strconv.Atoi(env("POD_LINK_STATUS_PERIOD_S", "60"))
	if err != nil || statusSecs < 1 {
		return c, fmt.Errorf("POD_LINK_STATUS_PERIOD_S=%q is not a positive integer",
			os.Getenv("POD_LINK_STATUS_PERIOD_S"))
	}
	c.statusPeriod = time.Duration(statusSecs) * time.Second
	if c.role != "publisher" && c.role != "subscriber" {
		return c, fmt.Errorf("POD_LINK_ROLE must be publisher or subscriber, got %q", c.role)
	}
	return c, nil
}

// nodeName is the HOST's name, read from the mount the stack provides. Inside a
// container os.Hostname() is the container id, which changes on every recreate --
// the same reason campod-accel and capture.py read this file (#272).
func nodeName() string {
	if b, err := os.ReadFile("/etc/host-hostname"); err == nil {
		if n := strings.TrimSpace(string(b)); n != "" {
			return n
		}
	}
	h, _ := os.Hostname()
	return h
}

// readFlagFile reports whether a one-line boolean file says yes. Absent or
// unreadable is NO, matching capture.py: a control whose failure mode is "capture
// forever" is the behaviour being removed.
func readFlagFile(path string) bool {
	b, err := os.ReadFile(path)
	if err != nil {
		return false
	}
	switch strings.TrimSpace(string(b)) {
	case "1", "true", "on", "yes":
		return true
	}
	return false
}

// collecting reports whether any of the collect files reads true, and the first one that
// does, by base name, as the reason.
func collecting(files []string) (bool, string) {
	for _, f := range files {
		if f != "" && readFlagFile(f) {
			return true, filepath.Base(f)
		}
	}
	return false, ""
}

// intentPayload is the capture intent the publisher puts on the bus.
func intentPayload(files []string) string {
	if on, why := collecting(files); on {
		return fmt.Sprintf(`{"capture":true,"reason":%q}`, why)
	}
	return `{"capture":false,"reason":"not collecting"}`
}

// writeFlagFile writes atomically -- temp then rename -- so capture.py's once-per-
// tick read can never see a half-written value. Same discipline as the arm file
// the router writes.
func writeFlagFile(path string, on bool) error {
	body := "0\n"
	if on {
		body = "1\n"
	}
	tmp := path + ".tmp"
	if err := os.WriteFile(tmp, []byte(body), 0o644); err != nil {
		return err
	}
	return os.Rename(tmp, path)
}

func clientFor(c config, onConnect mqtt.OnConnectHandler) mqtt.Client {
	status := topicFor(c.node)
	opts := mqtt.NewClientOptions().
		AddBroker(c.broker).
		SetClientID(fmt.Sprintf("pod-link-%s-%s", c.role, c.node)).
		SetCleanSession(false).
		// Reconnect forever. A pod that loses the broker mid-flight is a fault,
		// not a case to design around -- but it must come back by itself when the
		// fault clears, because nothing on the vehicle is going to restart it.
		SetAutoReconnect(true).
		SetConnectRetry(true).
		SetConnectRetryInterval(5*time.Second).
		SetMaxReconnectInterval(30*time.Second).
		SetKeepAlive(10*time.Second).
		// A last will, retained, so a pod that drops off says so in the same place
		// it says everything else. Absence and silence look identical otherwise.
		SetWill(status, `{"state":"gone"}`, 1, true).
		SetOnConnectHandler(onConnect)
	opts.SetConnectionLostHandler(func(_ mqtt.Client, err error) {
		fmt.Fprintf(os.Stderr, "pod-link: connection lost: %v\n", err)
	})
	return mqtt.NewClient(opts)
}

// publish with QoS 1 and retain. QoS 1 because losing a capture command is losing
// the flight; at-least-once with an idempotent payload is the right trade.
func publish(cl mqtt.Client, topic, payload string) {
	t := cl.Publish(topic, 1, true, payload)
	if !t.WaitTimeout(5*time.Second) || t.Error() != nil {
		fmt.Fprintf(os.Stderr, "pod-link: publish %s failed: %v\n", topic, t.Error())
	}
}

// publishStatus is QoS 0, retained, and NOT waited on.
//
// Different trade from intent, on purpose. A status document is a snapshot that is
// replaced every few seconds, so one lost in flight costs nothing -- the next
// carries the same answer, and the retained value a late subscriber reads is
// whichever arrived last either way. Waiting on it would be worse than useless: a
// 5 s acknowledgement wait inside a 5 s tick is a loop that can fall behind the
// thing it is reporting.
func publishStatus(cl mqtt.Client, topic, payload string) {
	cl.Publish(topic, 0, true, payload)
}

// seenIntent remembers the last intent payload as RECEIVED, verbatim, and whether it
// parsed. It goes in the status document so "did my publish arrive, and what did the
// pod make of it" is answerable from the bus rather than by reading a container log
// over ssh -- which is the diagnosis path that the substring bug made necessary.
type seenIntent struct {
	mu      sync.Mutex
	payload string
	atBootS float64
	err     string
}

func (s *seenIntent) set(payload string, err error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.payload, s.atBootS = payload, uptimeS()
	s.err = ""
	if err != nil {
		s.err = err.Error()
	}
}

func (s *seenIntent) snapshot() (payload string, atBootS float64, errText string) {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.payload, s.atBootS, s.err
}

// wanted is what this pod has been told to be, per concern.
//
// Guarded because paho delivers messages on its own goroutine while the reconcile
// tick reads them. Small and explicit beats clever: there are two scalars here and
// they change when a person publishes.
type wanted struct {
	mu sync.Mutex
	m  map[string]string
}

func newWanted() *wanted { return &wanted{m: map[string]string{}} }

func (w *wanted) set(concern, value string) {
	w.mu.Lock()
	defer w.mu.Unlock()
	w.m[concern] = value
}

// snapshot copies the map so the reconcile pass works from a stable view and
// never holds the lock across a syscall.
func (w *wanted) snapshot() map[string]string {
	w.mu.Lock()
	defer w.mu.Unlock()
	out := make(map[string]string, len(w.m))
	for k, v := range w.m {
		out[k] = v
	}
	return out
}

// run connects, subscribes, and then reconciles on a tick until stopped.
//
// One function for both roles. The role adds the arm-file poll (publisher) or the
// capture-flag write (subscriber); everything else -- services, stack, radio, reboot,
// the status document -- is the same on both, because both are devices somebody needs
// to put into a known state from the bench without an ssh session.
func run(c config, stop <-chan struct{}) error {
	status := topicFor(c.node)
	want := newWanted()
	seen := &seenIntent{}
	quiesced := &quiesceResult{}
	h := &host{}
	// Declared here and assigned below, because the quiesce handler is registered on
	// connect -- before the closure's definition in source order -- and needs to call it.
	var publishStatusNow func()

	// Publisher state: the last intent published. Guarded because the on-connect
	// handler clears it from paho's goroutine while the loop below reads it, and
	// losing that write means no republish after a reconnect -- which matters because
	// the broker holds no retained state across a restart of its own.
	var mu sync.Mutex
	var lastIntent string

	cl := clientFor(c, func(cl mqtt.Client) {
		fmt.Printf("pod-link: connected to %s as %s\n", c.broker, c.role)
		mu.Lock()
		lastIntent = ""
		mu.Unlock()

		if c.role == "subscriber" {
			t := cl.Subscribe(topicIntent, 1, func(_ mqtt.Client, m mqtt.Message) {
				body := string(m.Payload())
				capture, err := parseIntent(body)
				// EVERY intent message leaves a trace, not just one that changes
				// something. The substring bug this replaced was invisible for exactly
				// that reason: it parsed a hand-published payload as false, the applied
				// value was already false, so nothing logged and the status reported
				// `false` as though that were what had been asked for. "Did my publish
				// arrive" has to be answerable from the device.
				fmt.Printf("pod-link: intent %q -> capture=%t%s\n", body, capture,
					map[bool]string{true: "", false: " (UNPARSEABLE, failing closed)"}[err == nil])
				seen.set(body, err)
				want.set("capture", fmt.Sprintf("%t", capture))
				// Written here rather than on the tick: arm comes from the operator's
				// controller and the first frame should not wait a status period on top
				// of the publisher's poll.
				if err := writeFlagFile(c.flagFile, capture); err != nil {
					fmt.Fprintf(os.Stderr, "pod-link: cannot write %s: %v\n", c.flagFile, err)
					return
				}
			})
			if !t.WaitTimeout(10*time.Second) || t.Error() != nil {
				fmt.Fprintf(os.Stderr, "pod-link: subscribe %s failed: %v\n", topicIntent, t.Error())
			}
		}

		// One subtree for every desired-state concern. Recorded here and acted on by
		// the tick, so the whole of this device's state is decided in one place from
		// one view.
		dt := cl.Subscribe(desiredPrefix(c.node)+"#", 1, func(_ mqtt.Client, m mqtt.Message) {
			k := concern(c.node, m.Topic())
			if k == "" {
				return
			}
			v := strings.TrimSpace(string(m.Payload()))
			fmt.Printf("pod-link: desired %s -> %q\n", k, v)
			want.set(k, v)
		})
		if !dt.WaitTimeout(10*time.Second) || dt.Error() != nil {
			fmt.Fprintf(os.Stderr, "pod-link: subscribe desired failed: %v\n", dt.Error())
		}

		// Reboot is not a state, so it happens here rather than on the tick. Refused if
		// retained, because the device would come back and read the same instruction.
		rt := cl.Subscribe(rebootTopic(c.node), 1, func(_ mqtt.Client, m mqtt.Message) {
			if m.Retained() {
				fmt.Fprintf(os.Stderr, "pod-link: refusing a retained reboot request; "+
					"it would re-apply on every boot. Publish it with retain off\n")
				return
			}
			fmt.Printf("pod-link: reboot requested: %s\n", strings.TrimSpace(string(m.Payload())))
			if err := h.reboot(); err != nil {
				fmt.Fprintf(os.Stderr, "pod-link: reboot failed: %v\n", err)
			}
		})
		if !rt.WaitTimeout(10*time.Second) || rt.Error() != nil {
			fmt.Fprintf(os.Stderr, "pod-link: subscribe reboot failed: %v\n", rt.Error())
		}

		// Quiesce, for the same reason as reboot: an action, handled on arrival rather
		// than on the tick, because the caller is waiting to run a command.
		qt := cl.Subscribe(quiesceTopic(c.node), 1, func(_ mqtt.Client, m mqtt.Message) {
			if m.Retained() {
				fmt.Fprintf(os.Stderr, "pod-link: refusing a retained quiesce; it would "+
					"stop collection again on every boot. Publish it with retain off\n")
				return
			}
			units := collectionUnits()
			if len(units) == 0 {
				fmt.Printf("pod-link: quiesce requested (%s), but POD_LINK_COLLECTION_UNITS "+
					"is empty, so nothing here collects\n", strings.TrimSpace(string(m.Payload())))
				return
			}
			fmt.Printf("pod-link: quiesce requested (%s), stopping %s\n",
				strings.TrimSpace(string(m.Payload())), strings.Join(units, " "))
			err := h.quiesce(units)
			if err != nil {
				fmt.Fprintf(os.Stderr, "pod-link: quiesce: %v\n", err)
			} else {
				fmt.Printf("pod-link: quiesced, %s stopped\n", strings.Join(units, " "))
			}
			quiesced.record(uptimeS(), units, err)
			// Out of band rather than on the next tick: the caller published this and is
			// holding a command until it hears back, and the status period is 60 s.
			publishStatusNow()
		})
		if !qt.WaitTimeout(10*time.Second) || qt.Error() != nil {
			fmt.Fprintf(os.Stderr, "pod-link: subscribe quiesce failed: %v\n", qt.Error())
		}
	})
	if t := cl.Connect(); t.Wait() && t.Error() != nil {
		return t.Error()
	}

	// Two cadences. Intent is polled at the faster one because it carries arm state;
	// nothing waits on a status refresh.
	armTick := time.NewTicker(c.period)
	defer armTick.Stop()
	// The status cadence is itself a desired state, so a bench operator who is
	// watching can have it fast and a flying vehicle does not pay for a reading
	// nobody reads. Retained, like every other desire: a rate is a state, not a
	// command. Default 60 s; `desired/status_period` in seconds overrides it.
	statusPeriod := c.statusPeriod
	statusTick := time.NewTicker(statusPeriod)
	defer statusTick.Stop()

	publishIntent := func() {
		if c.role != "publisher" {
			return
		}
		payload := intentPayload(c.collectFiles)
		mu.Lock()
		changed := payload != lastIntent
		if changed {
			lastIntent = payload
		}
		mu.Unlock()
		if changed {
			publish(cl, topicIntent, payload)
			fmt.Printf("pod-link: intent -> %s\n", payload)
		}
	}

	publishStatusNow = func() {
		doc := reconcile(c, h, want)
		doc.LastIntent, doc.LastIntentAtBootS, doc.LastIntentError = seen.snapshot()
		if ok, atBootS, units, errText := quiesced.snapshot(); ok {
			doc.LastQuiesceAtBootS, doc.LastQuiesceUnits, doc.LastQuiesceError = atBootS, units, errText
		}
		if body, err := json.Marshal(doc); err == nil {
			publishStatus(cl, status, string(body))
		} else {
			fmt.Fprintf(os.Stderr, "pod-link: cannot marshal status: %v\n", err)
		}
	}

	publishIntent()
	publishStatusNow()

	for {
		select {
		case <-stop:
			fmt.Println("pod-link: stop requested")
			// Leave the capture flag as it is. A pod told to stop by being shut down is
			// a pod whose power is about to go, and that is the ordinary case rather
			// than an exception: the plug is the lifecycle here.
			cl.Disconnect(250)
			return nil
		case <-armTick.C:
			publishIntent()
		case <-statusTick.C:
			publishStatusNow()
			// Retime if somebody asked for a different cadence. Done here rather than
			// in the handler so the ticker is only ever touched by this goroutine.
			if want := desiredPeriod(want, c.statusPeriod); want != statusPeriod {
				fmt.Printf("pod-link: status period %s -> %s\n", statusPeriod, want)
				statusPeriod = want
				statusTick.Reset(statusPeriod)
			}
		}
	}
}

// parseIntent reads a capture intent payload.
//
// THIS REPLACED A SUBSTRING MATCH, `strings.Contains(payload, "capture":true)`, and the
// way that failed is worth keeping written down. Our own publisher emits exactly
// `{"capture":true,...}` with no spaces, so the flight path worked -- but a payload
// published by hand as standard JSON, `{"capture": true, "reason": "bench"}`, has a
// space after the colon and read as FALSE. Diagnosed on hardware (campod-se,
// 2026-10-07) only because somebody compared it against a topic that did work.
//
// So: parse it. Lenient about FORM, strict about ABSENCE --
//
//   - valid JSON with a boolean `capture` is the contract the publisher emits;
//   - a bare word (`true`, `1`, `on`, `yes`) is accepted too, because the bench case
//     that found this bug was a person with mosquitto_pub, and the desired-state topics
//     already use bare words;
//   - anything else is FALSE and returns an error, so it fails closed AND says so. A
//     gate whose failure mode is "capture everything forever" is the behaviour #439
//     removed; one whose failure mode is silence is what cost an afternoon here.
func parseIntent(payload string) (bool, error) {
	trimmed := strings.TrimSpace(payload)
	switch strings.ToLower(trimmed) {
	case "1", "true", "on", "yes":
		return true, nil
	case "0", "false", "off", "no":
		return false, nil
	}
	var doc struct {
		Capture *bool `json:"capture"`
	}
	if err := json.Unmarshal([]byte(trimmed), &doc); err != nil {
		return false, fmt.Errorf("intent %q is neither JSON nor a boolean word: %w", payload, err)
	}
	if doc.Capture == nil {
		return false, fmt.Errorf("intent %q carries no \"capture\" key", payload)
	}
	return *doc.Capture, nil
}

// desiredPeriod reads the wanted status cadence, falling back to the configured one.
//
// A value that does not parse, or is below a second, falls back rather than failing --
// and the status document carries the desire verbatim, so a consumer can see that what
// was asked for is not what is running. Floored at 1 s because a ticker cannot take
// less and because the point of this knob is to ask for LESS work, not more.
func desiredPeriod(want *wanted, fallback time.Duration) time.Duration {
	raw := want.snapshot()["status_period"]
	if raw == "" {
		return fallback
	}
	secs, err := strconv.Atoi(raw)
	if err != nil || secs < 1 {
		return fallback
	}
	return time.Duration(secs) * time.Second
}

// reconcile does one pass: observe, act where observation and desire disagree,
// and return the document describing both.
//
// Acting every pass rather than once per change is deliberate -- it is what makes
// this self-healing against a change made some other way (somebody turning the
// radio on by hand) and against an action that failed. The cost of a no-op pass is
// a comparison.
func reconcile(c config, h *host, want *wanted) *podStatus {
	w := want.snapshot()
	// The coordinator has no capture flag of its own; what it knows is the collect
	// state it publishes from, which is the honest thing for it to report.
	capture := readFlagFile(c.flagFile)
	if c.role == "publisher" {
		capture, _ = collecting(c.collectFiles)
	}
	doc := &podStatus{
		State:     "ok",
		Node:      c.node,
		Build:     buildSHA,
		AsOfBootS: uptimeS(),
		Capture:   capture,
		Stack:     unknown,
		Radio:     unknown,
		Desired:   w,
	}
	fail := func(format string, args ...any) {
		doc.Errors = append(doc.Errors, fmt.Sprintf(format, args...))
	}

	// Services, by systemd unit. The reason this granularity exists: the FC log pull
	// needs coordinator-mavlink to release /dev/ttyAMA0 while the rest of the stack runs.
	for k, v := range w {
		short, ok := strings.CutPrefix(k, "service/")
		if !ok || short == "" {
			continue
		}
		if v != stackRunning && v != stackStopped {
			fail("desired service/%s %q is not %q or %q", short, v, stackRunning, stackStopped)
			continue
		}
		name := unitName(short)
		state, err := h.unitState(name)
		if err != nil {
			fail("%v", err)
			continue
		}
		if doc.Services == nil {
			doc.Services = map[string]string{}
		}
		// Reported under the name that was asked for, not the normalised one, so a
		// consumer can match its own request without redoing the normalisation.
		doc.Services[short] = state
		if state == "not-found" {
			fail("no unit %s on this device", name)
			continue
		}
		if activeFromState(state) != v {
			if err := h.setUnit(name, v == stackRunning); err != nil {
				fail("%v", err)
			}
		}
	}

	// Capture. Written in the intent handler for latency; re-asserted here so a
	// write that failed transiently does not leave the pod dark for the flight
	// while the broker still holds the intent that would fix it.
	switch w["capture"] {
	case "true", "false":
		if got := fmt.Sprintf("%t", doc.Capture); c.role == "subscriber" && got != w["capture"] {
			if err := writeFlagFile(c.flagFile, w["capture"] == "true"); err != nil {
				fail("writing %s: %v", c.flagFile, err)
			} else {
				doc.Capture = w["capture"] == "true"
			}
		}
	}

	// Stack. ONLY WALKED WHEN SOMETHING ASKED, which is almost never.
	//
	// The walk is a few hundred in-memory reads and touches no card, but it is still
	// work done on a box whose characteristic failure is not making progress, and it
	// bought nothing in the normal case. The useful question is whether the stack's
	// containers are alive, and the camera and accel documents answer that
	// better than a process count does -- they carry an advancing as_of, a frame count
	// and a sample count, and they are two small tmpfs reads this pass makes anyway.
	//
	// So the observation happens when there is a desire to reconcile against it, and
	// `stack` reads `unknown` the rest of the time. Unknown because nobody looked, not
	// because something failed.
	switch w["stack"] {
	case stackStopped, stackRunning:
		own := ownInit()
		inits, err := stackInits(own)
		if err != nil {
			fail("listing container inits: %v", err)
			break
		}
		n := len(inits)
		doc.StackInits = &n
		doc.Stack = stackStopped
		if n > 0 {
			doc.Stack = stackRunning
		}
		if w["stack"] == stackStopped && n > 0 {
			if err := signalStack(inits); err != nil {
				fail("stopping the stack: %v", err)
			}
		}
		if w["stack"] == stackRunning {
			// NOT reconciled. Boot is what starts the stack -- its target is
			// WantedBy=multi-user.target -- and on this vehicle that happens by the
			// power plug, several times a session.
			_ = n
		}
	case "":
	default:
		fail("desired stack %q is not %q or %q", w["stack"], stackRunning, stackStopped)
	}

	// Radio. Read every pass, because "is this pod's radio on" is worth knowing
	// unasked -- but a FAILED read is only an error when somebody wanted a radio
	// state. A device with no D-Bus socket mounted reports `radio: unknown`, which
	// is the fact rather than a fault, and repeating it as an error every five
	// seconds would bury the ones that mean something.
	radio, radioErr := h.radio()
	doc.Radio = radio
	switch wantRadio := w["radio"]; wantRadio {
	case radioOpen, radioClosed:
		if radioErr != nil {
			fail("%v", radioErr)
		} else if radio != wantRadio {
			if err := h.setRadio(wantRadio); err != nil {
				fail("%v", err)
			}
		}
	case "":
	default:
		fail("desired radio %q is not %q or %q", wantRadio, radioOpen, radioClosed)
	}

	// The two capture processes' own documents, verbatim.
	if cam, err := passThrough(c.cameraStatusFile); err != nil {
		fail("%v", err)
	} else {
		doc.Camera = cam
	}
	if acc, err := passThrough(c.accelStatusFile); err != nil {
		fail("%v", err)
	} else {
		doc.Accel = acc
	}
	if fc, err := thisBootDoc(c.fcLinkFile); err != nil {
		fail("%v", err)
	} else {
		doc.FC = fc
	}
	rtc, errs := clockDoc(c, time.Now())
	for _, err := range errs {
		fail("%v", err)
	}
	doc.RTC = rtc
	// After every document it reads, because it is one verdict over them. See
	// podStatus.Ready.
	doc.Ready = podReady(doc.Camera, doc.Accel, doc.RTC)

	doc.SelfRSSBytes, doc.SelfMajorFaults = selfCost()
	if r, w, window, ok := cardRates(time.Now()); ok {
		doc.CardReadBytesPerS, doc.CardWriteBytesPerS, doc.CardWindowS = &r, &w, window
	}
	if l, ok := load1(); ok {
		doc.Load1 = &l
	}

	if free, err := freeBytes(c.dataDir); err != nil {
		fail("%v", err)
	} else {
		doc.DataFreeBytes = free
	}

	return doc
}

// signalStop closes the returned channel on SIGTERM or SIGINT.
//
// The roles take a plain channel rather than installing handlers themselves, so
// the end-to-end test can run both of them against a real broker and shut them
// down deterministically -- a test process cannot send itself SIGTERM without
// ending the run.
func signalStop() <-chan struct{} {
	sig := make(chan os.Signal, 1)
	signal.Notify(sig, syscall.SIGINT, syscall.SIGTERM)
	stop := make(chan struct{})
	go func() {
		<-sig
		close(stop)
	}()
	return stop
}

// The Go runtime, held down.
//
// GOMAXPROCS(1) because this process has nothing to parallelise -- it waits, and
// occasionally writes a small file -- and every additional P costs the runtime a
// scheduler structure and a thread stack on a board with 417 MiB and no swap.
//
// A soft memory limit as a backstop rather than a tuning knob: it makes the runtime
// return pages eagerly instead of sitting on a heap it grew once. The steady heap here
// is a few KB a tick, so this should never bind -- it exists so that if something ever
// does allocate, it is bounded rather than competing with the camera's buffers.
//
// Neither of these is the main lever. The main lever is how often this process is
// woken at all, which is why the status period defaults slow and is a desired state.
func limitRuntime() {
	runtime.GOMAXPROCS(1)
	debug.SetMemoryLimit(32 << 20)
}

func main() {
	limitRuntime()
	c, err := loadConfig()
	if err != nil {
		fmt.Fprintf(os.Stderr, "pod-link: %v\n", err)
		os.Exit(2)
	}
	fmt.Printf("pod-link: role=%s node=%s broker=%s build=%s\n", c.role, c.node, c.broker, buildSHA)
	stop := signalStop()
	if c.role == "subscriber" {
		if err := os.MkdirAll(filepath.Dir(c.flagFile), 0o755); err != nil {
			fmt.Fprintf(os.Stderr, "pod-link: %v\n", err)
			os.Exit(1)
		}
	}
	err = run(c, stop)
	if err != nil {
		fmt.Fprintf(os.Stderr, "pod-link: %v\n", err)
		os.Exit(1)
	}
}
