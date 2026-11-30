// An NPC's AI variables as a record row (ADR-062's SetAV row as amended,
// ADR-068 rung 4's state rows; the server's rule is wire-rules ai_variables):
// the simulator's engine runs Actor.SetActorValue as before, and a call on
// Variable01 to Variable10, the values the NPC's packages' and idles'
// conditions read, is queued for the server so every copy and the next game
// that simulates the NPC hold it. Its piece of state is the variable, so the
// last value of a variable wins in the queue. Any other actor value is the
// simulator's alone and never leaves its seat.
const AI_VARIABLE = /^variable(0[1-9]|10)$/i;

// the piece of state a SetActorValue call's name argument sets ("av
// variable03"), or undefined when it names no AI variable
export const aiVariableSlot = (name: unknown): string | undefined =>
  typeof name === 'string' && AI_VARIABLE.test(name)
    ? `av ${name.toLowerCase()}`
    : undefined;
