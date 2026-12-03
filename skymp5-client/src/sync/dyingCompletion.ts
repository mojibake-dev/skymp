// ADR-050 decision 2: a copy the server's word killed sits dying until its
// engine completes the death, which a puppet's engine, its AI off, never does
// (the engine ticks fDyingTimer in the AI update alone: ChangeForm.cpp's read
// 5). The seat asks the platform to complete it (completeDying), once an
// update while the kill's queued task lands, for the engine's own dying timer
// at most.
export const DYING_ASK_MS = 2000;

// whether to ask again on the next update, `askedMs` after the first ask
export const asksAgain = (askedMs: number): boolean => Number.isFinite(askedMs) && askedMs >= 0 && askedMs < DYING_ASK_MS;
