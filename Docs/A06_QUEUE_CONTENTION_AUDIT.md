# Queued Actions & Slot Contention Audit (#140 / A06)

Audited at candidate base `abd6df660073e72b4acee77fb67cfffefc22b2cf` (`codex/construction-refresh`).

## Verified Mechanisms

1. **Single-slot mutual exclusion & crash-recovery guard**:
   - `FTtdOpenTTDClient::AcquireRequestMutex()` (`ue_project/Source/Ttd3dGame/Private/TtdOpenTTDClient.cpp:235-255`) acquires `Ttd3dBridge::REQUEST_MUTEX_NAME` with zero timeout, then verifies `RequestSequence == 0 || RequestSequence == ResponseSequence` (`TtdOpenTTDClient.cpp:245-252`). If an in-flight request from a prior client has not yet completed, it releases the mutex and returns `false` rather than overwriting the slot.
   - `FTtdOpenTTDClient::RequestRegion()` (`TtdOpenTTDClient.cpp:284-291`) and sibling request methods reject new submissions while `OutstandingSequence != 0`.
2. **Sequence allocation & wrap-around**:
   - `FTtdOpenTTDClient::AllocateSequence()` (`TtdOpenTTDClient.cpp:268-277`) increments `NextSequence` and wraps `<= 0` back to `1`.
   - On connect (`TtdOpenTTDClient.cpp:140-143`), `NextSequence` initializes to `FMath::Max(LastRequest, LastResponse) + 1`.
3. **Timeout & disconnect reset**:
   - `Connect()` and `Disconnect()` (`TtdOpenTTDClient.cpp:144-146, 173-179`) clear `OutstandingSequence`, `OutstandingKind`, `TimedOutFastForwardCommand`, and `OutstandingSinceSeconds`, and release the request mutex.
   - `TtdGameWorldActor.cpp:2257, 3410, 3458, 4705, 4770` track `NativeMapSignRequest.ExpireLostSubmission(...)` and `NativeFastForwardRequestState.TrackSubmitted(...)`.
4. **Portable FIFO queue**:
   - `src/sim_core/CommandQueue.cpp` provides FIFO command queuing in portable `sim_core`.

## Remaining Live Win64 Verification

- Saturate the single-request bridge slot, switch construction tools mid-flight, cancel/timeout a command, reconnect, and replace the map to prove bounded queuing, FIFO order, user feedback, and zero duplicate execution or replay into a replacement map.
