# Instructions

- Following Playwright test failed.
- Explain why, be concise, respect Playwright best practices.
- Provide a snippet of code with the fix, if possible.

# Test info

- Name: r1.spec.mjs >> R1: RomFS index + synchronous HTTP Range bridge
- Location: tests/browser/r1.spec.mjs:10:1

# Error details

```
Error: Error: RomFS read timed out
    at readBlocking (http://127.0.0.1:8080/runtime/web/romfs-test-worker.js:20:32)
    at main (http://127.0.0.1:8080/runtime/web/romfs-test-worker.js:39:19)

expect(received).toBe(expected) // Object.is equality

Expected: true
Received: false
```

# Page snapshot

```yaml
- generic [active] [ref=e1]:
  - heading "NxWeb — RomFS blocking read bridge" [level=1] [ref=e2]
  - generic [ref=e3]: FAILED
  - generic [ref=e4]: "{ \"ok\": false, \"error\": \"Error: RomFS read timed out\\n at readBlocking (http://127.0.0.1:8080/runtime/web/romfs-test-worker.js:20:32)\\n at main (http://127.0.0.1:8080/runtime/web/romfs-test-worker.js:39:19)\" }"
```