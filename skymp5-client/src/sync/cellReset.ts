// A cell's reset is its host's engine's (ADR-063). The server remembers one number per cell, the Calendar hour at
// which the cell's last host left it, and sends it once, with the first grant after the cell stood unhosted
// (HostGrant's leftHour). This game hands that hour to the platform once the grant's gate is open (resetCellIfDue),
// which gives it to the engine as the cell's detach time and runs the engine's own reset pass: the engine decides
// whether the cell is due, and each reset object's script then makes its own calls as this game's, the cell's owner.

// The hour a grant carries, as the engine can take it: a whole hour from 1 (0 is no detach time to the engine) up to
// 0xFFFFFFFE (0xFFFFFFFF is its mark for a forced reset). Anything else is no hour.
export const leftHourOf = (grant: { leftHour?: number }): number | undefined => {
    const hour = grant.leftHour;
    return typeof hour === "number" && Number.isInteger(hour) && hour >= 1 && hour <= 0xfffffffe ? hour : undefined;
};
