## Summary
-

## Cross-platform & security checklist
- [ ] Platform-independent logic placed in `shared/` (keeps Windows and Linux in sync)
- [ ] No secrets, tokens, `.env`, personal profiles, or `*.exe` committed
- [ ] Sandboxing, TLS fail-closed checks, and `shared/privacy.hpp` filters preserved
- [ ] `LICENSE` and `THIRD_PARTY_NOTICES.md` retained intact
- [ ] Tested on Linux CI / Windows build (note any untested platform honestly)
