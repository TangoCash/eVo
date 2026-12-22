# CI slots: the ca-ci module

- Finds the CI slots and the CAMs in them (name, CAIDs).
- Live TV through the CAM: automatically when the channel carries one of
  its CAIDs, always, or off. Also on another box's tuner (tuner sharing).
- CI+ modules (HD+): with the host certificates `root.pem`, `customer.pem`
  and `device.pem` in `/etc/ssl/certs`; the module is paired by itself, the
  pairing (`/etc/ci_auth_slot_<n>.bin`) is shared with neutrino.
- The CAM's menus and questions over everything, answered with the remote
  and the on-screen keyboard; also in the web interface.
