package main

import (
	"bufio"
	"os/exec"
	"strings"
	"testing"
	"time"

	"github.com/godbus/dbus/v5"
	"github.com/godbus/dbus/v5/prop"
)

// The radio verb against a real bus: a private dbus-daemon, and a stand-in for
// NetworkManager exporting WirelessEnabled through the standard Properties interface. A
// mock of godbus would have accepted the bare bool that the devices' NetworkManager
// refused; this goes through the same Properties.Set a device does.
func TestRadioOverARealBus(t *testing.T) {
	if _, err := exec.LookPath("dbus-daemon"); err != nil {
		t.Skip("no dbus-daemon here; the radio verb is only testable against a real bus")
	}
	daemon := exec.Command("dbus-daemon", "--session", "--nofork", "--print-address=1")
	out, err := daemon.StdoutPipe()
	if err != nil {
		t.Fatal(err)
	}
	if err := daemon.Start(); err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = daemon.Process.Kill(); _ = daemon.Wait() })
	addr, err := bufio.NewReader(out).ReadString('\n')
	if err != nil {
		t.Fatal(err)
	}
	addr = strings.TrimSpace(addr)

	connect := func() *dbus.Conn {
		t.Helper()
		c, err := dbus.Connect(addr)
		if err != nil {
			t.Fatal(err)
		}
		t.Cleanup(func() { c.Close() })
		return c
	}

	nm := connect()
	props, err := prop.Export(nm, nmPath, prop.Map{
		"org.freedesktop.NetworkManager": {
			"WirelessEnabled": {Value: true, Writable: true, Emit: prop.EmitTrue},
		},
	})
	if err != nil {
		t.Fatal(err)
	}
	if reply, err := nm.RequestName(nmService, dbus.NameFlagDoNotQueue); err != nil || reply != dbus.RequestNameReplyPrimaryOwner {
		t.Fatalf("could not take %s on the test bus: %v %v", nmService, reply, err)
	}

	// godbus's own Properties handler accepts a bare bool where NetworkManager's does not,
	// so the round trip alone cannot catch the defect. The signature on the wire can: a
	// monitor sees every Properties.Set, and Properties.Set is `ssv`.
	mon := connect()
	if err := mon.BusObject().Call("org.freedesktop.DBus.Monitoring.BecomeMonitor", 0,
		[]string{"type='method_call',interface='org.freedesktop.DBus.Properties',member='Set'"},
		uint32(0)).Err; err != nil {
		t.Fatal(err)
	}
	seen := make(chan *dbus.Message, 4)
	mon.Eavesdrop(seen)

	h := &host{conn: connect()}
	if got, err := h.radio(); err != nil || got != radioOpen {
		t.Fatalf("radio() = %q, %v; want open", got, err)
	}
	if err := h.setRadio(radioClosed); err != nil {
		t.Fatalf("setRadio(closed): %v", err)
	}
	// The monitor also delivers the bus's own signals; the Set call is the one to check.
	deadline := time.After(2 * time.Second)
	for found := false; !found; {
		select {
		case m := <-seen:
			if m.Type != dbus.TypeMethodCall || m.Headers[dbus.FieldMember].Value() != "Set" {
				continue
			}
			found = true
			if sig := m.Headers[dbus.FieldSignature].Value().(dbus.Signature).String(); sig != "ssv" {
				t.Fatalf("Properties.Set went out as %q; NetworkManager requires ssv", sig)
			}
		case <-deadline:
			t.Fatal("the monitor saw no Properties.Set")
		}
	}
	if v, err := props.Get("org.freedesktop.NetworkManager", "WirelessEnabled"); err != nil || v.Value() != false {
		t.Fatalf("WirelessEnabled is %v (%v) after closing; want false", v, err)
	}
	if got, err := h.radio(); err != nil || got != radioClosed {
		t.Fatalf("radio() after closing = %q, %v; want closed", got, err)
	}
	if err := h.setRadio(radioOpen); err != nil {
		t.Fatalf("setRadio(open): %v", err)
	}
	if got, _ := h.radio(); got != radioOpen {
		t.Fatalf("radio() after opening = %q; want open", got)
	}
}
