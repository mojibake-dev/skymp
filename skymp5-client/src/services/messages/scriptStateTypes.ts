// ADR-068 decision 5 (the script record): one
// reference's Papyrus state as the engine's own save writes it (per
// attached script its type, its state,
// its flags and every variable in positional order, parent first, the count
// the type chain's total), shared by ScriptState 76 and ScriptStateApply 77.
// JSON field names as wire-schema's ScriptHandle, ScriptValue, ScriptVar and
// ScriptObjectState read them; an absent optional is None on the wire

// an object variable's handle (the VM's own, adr065 Q1): kind 0 a plain
// form's (mid 0xFFFF, the form id low), portable between seats; kinds 1 and
// 2 name seat-local objects and are applied as None
export interface ScriptHandle {
    kind: number;  // the handle's kind, 0 to 2
    mid: number;   // its middle 16 bits
    form: number;  // the form id it names (never 0x14 and never 0xff000000 and up: the platform writes such a handle as None, "seatLocal")
    type: string;  // the object's script type ("defaultPillarPuzzleLever")
}

// one value by its folded type (CommonLibSSE-NG include/RE/T/TypeInfo.h:14-28,
// :52): k 0 None, 1 an object (`o`; none for a typed None), 2 a string (`s`),
// 3 an int (`i`), 4 a float (`f`, finite), 5 a bool (`b`)
export interface ScriptValue {
    k: number;
    i?: number;
    f?: number;
    b?: boolean;
    s?: string;
    o?: ScriptHandle;
}

// one variable: a value, or k 10 to 15 an array of kind k-10 (`a`, at most
// 128 elements, A/Array.h:69) with `elem` the element's type for an object
// array (11)
export interface ScriptVar extends ScriptValue {
    elem?: string;
    a?: ScriptValue[];
}

// one attached script (at most 16 a reference): its type, its current state
// ("" the empty state), Object::Save's flag byte (0x01 constructed, 0x02
// valid, 0x04 lock held, 0x08 initialized; the validator wants 0x01 and 0x08
// and refuses 0x04) and its variables in positional order (at most 512)
export interface ScriptObjectState {
    type: string;
    state: string;
    flags: number;
    vars: ScriptVar[];
}

// ADR-097 decision 2 (a world object's one-time work is the player's whose
// visit taught it): a per-player image, the fields a teaching visit changed.
// One variable by its index in its script's record (positional, parent
// first) and its value; one script by its type (the record's exact name),
// its state when the image sets one and its variables; the image, its
// scripts and the object's own disabled flag when the visit changed it. JSON
// field names as wire-schema's ScriptImage reads them (each type once, each
// index once and below 512, each value a record variable's shape)
export interface ScriptImageVar {
    at: number;
    v: ScriptVar;
}

export interface ScriptImageScript {
    type: string;
    state?: string | null;
    vars: ScriptImageVar[];
}

export interface ScriptImage {
    scripts: ScriptImageScript[];
    disabled?: boolean | null;
}
