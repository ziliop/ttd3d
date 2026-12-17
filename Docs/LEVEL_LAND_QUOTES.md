# Level Land estimates

Protocol 169 retains its existing shared layout and LevelLand request (53). The additive EstimateLevelLand request (158) only queries native cost and does not post a command. Its argument retains the existing diagonal boolean. An older helper rejects unknown request 158; it must never receive a quote flag in request 53, since that helper interprets any nonzero argument as diagonal and performs the command.

Shift-release requests an estimate; an ordinary release executes LevelLand. Estimates use the local company context in network games; the existing restriction on executing LevelLand over the bridge in network games remains unchanged. A matching helper is required for estimates.
