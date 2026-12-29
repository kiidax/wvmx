# wvmx

Lightweight VMM for Linux/Windows host and Plan9 guest.
wvmx uses KVM on Linux host, Windows Hypervisor Platform on Windows host.

wvmx is derived from 9front's `/sys/src/cmd/vmx`

# Usage

wvmx is under development. It is very far from daily usage quality.
It can boot 9pc64 with virtio devices.

- Only one guest processor
- Video device: not supported
- Virtio block device: working
- Virtio net device: not working
- Serial device: working
- Iterrupt handling is very rough. It must be fixed.

```sh
wvmx -c stdio -d 9front.amd64.iso 9pc64 console=0
```
