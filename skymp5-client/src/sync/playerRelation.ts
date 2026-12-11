// A faction's relation to a players' faction is each player's own: one engine holds one relation per pair of factions,
// toward its own player. A script this game runs for another player (a trigger that player walked into, in a cell this
// game hosts) never writes it here; the platform forwards it to that player's own game (ActRoute.h), and the faction's
// members this game simulates then fight that player's figure here as the relation would have them, or stand down from
// it.

export interface RelationWrite {
    fn: string;
    // the faction the call was made on, and its first argument's faction
    self: number;
    other: number;
    // the call's flags (SetAlly's and SetEnemy's two) and its number (SetReaction's)
    first: boolean;
    second: boolean;
    value: number | undefined;
    // the acting player, by its server id
    acting: number;
}

export interface RelationFight {
    // the faction whose members fight or stand down
    faction: number;
    // the acting player, by its server id
    acting: number;
    // true: they fight the acting player's figure; false: they stand down from it
    fight: boolean;
}

interface Call {
    kind: string;
    cls: string;
    fn: string;
    self: number;
    args: unknown[];
    acting?: number;
}

const formOf = (arg: unknown): number => {
    if (arg === null || typeof arg !== "object") {
        return 0;
    }
    const id = (arg as { formId?: unknown }).formId;
    return typeof id === "number" && Number.isInteger(id) ? id : 0;
};

// A faction's relation write this game forwarded for an acting player (kind "forward" on a Faction native, the platform
// forwarding only one that names a players' faction), as the batch carries it; undefined for any other call. JS state
// alone
export const relationWrite = (call: Call): RelationWrite | undefined => {
    const other = formOf(call.args[0]);
    if (call.kind !== "forward" || call.cls !== "Faction" || !call.acting || other === 0) {
        return undefined;
    }
    return {
        fn: call.fn,
        self: call.self,
        other,
        first: call.args[1] === true,
        second: call.args[2] === true,
        value: typeof call.args[1] === "number" ? call.args[1] : undefined,
        acting: call.acting,
    };
};

// What such a write does to the members of its faction that is not the players' (`playersIn`: whether this game's own
// player is in a faction, as its engine says): Faction's SetEnemy(other, selfNeutral, otherNeutral) makes the two
// enemies (a neutral with its flag), SetAlly an ally or a friend, SetReaction(other, value) sets the self's reaction alone
// (1 enemy). The members' side is the self's flag when the other is the players', the other's when the self is; a
// reaction set by the players' faction decides nothing of the members'. Undefined when neither side or both are the
// players'
export const relationFight = (write: RelationWrite, playersIn: (faction: number) => boolean): RelationFight | undefined => {
    const selfPlayers = playersIn(write.self);
    const otherPlayers = playersIn(write.other);
    if (selfPlayers === otherPlayers) {
        return undefined;
    }
    const membersAreSelf = otherPlayers;
    const faction = membersAreSelf ? write.self : write.other;
    const neutral = membersAreSelf ? write.first : write.second;
    switch (write.fn.toLowerCase()) {
        case "setenemy":
            return { faction, acting: write.acting, fight: !neutral };
        case "setally":
            return { faction, acting: write.acting, fight: false };
        case "setreaction":
            return membersAreSelf ? { faction, acting: write.acting, fight: write.value === 1 } : undefined;
        default:
            return undefined;
    }
};
