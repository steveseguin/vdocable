const { test } = require("node:test");
const assert = require("node:assert/strict");
const { spawn } = require("node:child_process");
const { once } = require("node:events");
const { createServer } = require("node:http");
const { createInterface } = require("node:readline");
const { chromium } = require("@playwright/test");

test("Windows audio reaches a browser over WebRTC", { timeout: 45000 }, async (t) => {
  const browser = await chromium.launch({ channel: process.env.VDO_TEST_BROWSER || "msedge" });
  t.after(() => browser.close());
  const site = createServer((req, res) => {
    res.writeHead(200, { "Content-Type": "text/html" });
    res.end("<body></body>");
  });
  site.listen(0, "127.0.0.1");
  await once(site, "listening");
  t.after(() => site.close());
  const page = await browser.newPage();
  await page.goto("http://127.0.0.1:" + site.address().port);
  const publisher = spawn(process.env.VDO_TEST_PUBLISHER, ["--browser"], {
    windowsHide: true,
    stdio: ["ignore", "pipe", "inherit"]
  });
  t.after(() => {
    if (publisher.exitCode === null) publisher.kill();
  });
  const closed = once(publisher, "close");
  let port;
  const lines = createInterface({ input: publisher.stdout });
  for await (const line of lines) {
    const match = line.match(/^VIEWER_PORT=(\d+)$/);
    if (match) {
      port = Number(match[1]);
      break;
    }
  }
  assert.ok(port, "native publisher exited before the browser connected");
  // Use an isolated local origin, with no microphone, public signaling or STUN.
  const stats = await page.evaluate(async (port) => {
    const socket = new WebSocket("ws://127.0.0.1:" + port);
    socket.onopen = () => socket.send(JSON.stringify({ ready: true }));
    const pc = new RTCPeerConnection({ iceServers: [] });
    const output = document.createElement("audio");
    output.muted = true;
    output.autoplay = true;
    document.body.append(output);
    pc.ontrack = ({ track }) => { output.srcObject = new MediaStream([track]); };
    let failure;
    socket.onmessage = async ({ data }) => {
      try {
        const { UUID, session, description, candidate } = JSON.parse(data);
        if (description) {
          pc.onicecandidate = ({ candidate }) => {
            if (candidate) socket.send(JSON.stringify({ UUID, session, candidate }));
          };
          await pc.setRemoteDescription(description);
          await pc.setLocalDescription(await pc.createAnswer());
          socket.send(JSON.stringify({ UUID, session, description: pc.localDescription }));
        } else if (candidate) {
          await pc.addIceCandidate(candidate);
        }
      } catch (error) {
        failure = error;
      }
    };
    for (let attempt = 0; attempt < 150; ++attempt) {
      await new Promise((resolve) => setTimeout(resolve, 100));
      if (failure) throw failure;
      const stats = await pc.getStats();
      const rx = [...stats.values()].find((r) => r.type === "inbound-rtp" && r.kind === "audio");
      if (rx?.totalSamplesReceived >= 48000 && rx.packetsReceived >= 90) {
        socket.send(JSON.stringify({ receivedAudio: true }));
        return { codec: stats.get(rx.codecId).mimeType, packets: rx.packetsReceived, samples: rx.totalSamplesReceived };
      }
      if (pc.connectionState === "failed" || socket.readyState === WebSocket.CLOSED) break;
    }
    throw new Error("No audio received. WebRTC state was " + pc.connectionState);
  }, port);
  t.diagnostic(JSON.stringify({ version: browser.version(), ...stats }));
  assert.equal(stats.codec.toLowerCase(), "audio/opus");
  const [code] = await closed;
  assert.equal(code, 0, "native viewer cleanup failed");
});
