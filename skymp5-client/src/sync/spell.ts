import { Actor, Game, Spell, printConsole } from 'skyrimPlatform';

// The spells a player has
// learned: the server's list is
// applied as a DIFF against what the actor has, never as a wipe and a
// re-add. On a reconnect with the game
// process up, removing every spell and adding the server's fifteen in the
// same frame left the player with its save's two base spells alone while a
// fresh launch, which removes nothing, applied all seventeen.
// A spell the server lists stays untouched; a listed spell the actor lacks
// is added; one summary line names the counts, and a second pass a second
// later adds whatever did not stick.
// The sync owns only the spells a record put on the player (ADR-063): each
// login's list in this game process, and each add the server made since a
// login. Of the actor's spells the new list lacks it removes those alone. A
// spell a quest alias, a perk or a script of this game granted (an alias's
// ability, a full armor set's bonus, an init quest's grant) is the grant's,
// whatever its type, and stays: a first login in a process removes nothing,
// and a later one takes back what an earlier record gave.

const spellIdsOf = (actor: Actor): number[] => {
  const ids = new Array<number>();
  for (let i = 0; i < actor.getSpellCount(); i++) {
    const spell = actor.getNthSpell(i);
    if (spell) {
      ids.push(spell.getFormID());
    }
  }
  return ids;
};

// the login's FIRST pass
// also syncs against the login's list, one Utility.wait after the
// CreateActor, so a spell added in that window (the server's Actor.AddSpell
// snippet on this seat's own player, or a script's AddSpell on it that this
// seat reported) was removed as one the server does not list. Every spell
// added to the player since its CreateActor is kept here, noted by
// SpSnippetService and ScriptCallService, and no pass of that login removes
// one of them; the player's next CreateActor (remoteServer.ts) folds them
// into the sync's own and clears the set.
const addedSinceLogin = new Set<number>();

// the spells a record of this game process put on the player: every login's
// list, and every add noted since a login. No other spell is the sync's to
// remove.
const putOnByRecord = new Set<number>();

export const resetSpellsAddedSinceLogin = (): void => {
  addedSinceLogin.forEach((id) => putOnByRecord.add(id));
  addedSinceLogin.clear();
};

export const noteSpellAddedSinceLogin = (spellId: number): void => {
  if (spellId !== 0) {
    addedSinceLogin.add(spellId);
  }
};

// Removes the actor's added spells the server does not list that a record
// put on, and adds the listed ones it lacks; returns what it changed and what
// it could not.
// addOnly: the login's second pass, a second after the
// first, adds what did not stick and removes nothing. Its list is the
// login's, so a spell the server or a script added in that second (the
// first AddSpell of b8780 in a vampire turn, removed 0.3 s after it was
// recorded; the two
// Apocalypse abilities WB_Manager_Script had just re-added) is not
// in it, and a remove there takes back what the record holds.
export const syncSpells = (
  actor: Actor,
  serverSpellIds: Array<number>,
  addOnly = false,
): { removed: number; added: number; missing: number[] } => {
  const wanted = new Set<number>(serverSpellIds);
  const unlisted = addOnly ? [] : spellIdsOf(actor).filter((id) => !wanted.has(id));
  const extra = unlisted.filter((id) => !addedSinceLogin.has(id) && putOnByRecord.has(id));
  const kept = unlisted.filter((id) => addedSinceLogin.has(id)).length;
  const granted = unlisted.length - extra.length - kept;
  let removed = 0;
  for (const id of extra) {
    const spell = Spell.from(Game.getFormEx(id));
    if (spell && actor.removeSpell(spell)) {
      removed++;
    }
  }
  let added = 0;
  const missing = new Array<number>();
  for (const id of serverSpellIds) {
    const spell = Spell.from(Game.getFormEx(id));
    if (!spell) {
      missing.push(id);
      continue;
    }
    if (actor.hasSpell(spell)) {
      continue;
    }
    if (actor.addSpell(spell, false)) {
      added++;
    } else {
      missing.push(id);
    }
  }
  printConsole(
    `syncSpells${addOnly ? ' (add-only pass)' : ''}: ${serverSpellIds.length} listed, ${removed} removed, ${added} added, ${missing.length} missing` +
      (missing.length
        ? ` (${missing.map((id) => id.toString(16)).join(' ')})`
        : '') +
      (kept ? `, ${kept} kept, added since the login` : '') +
      (granted ? `, ${granted} left, the game's own grants` : ''),
  );
  serverSpellIds.forEach((id) => putOnByRecord.add(id));
  return { removed, added, missing };
};

export const removeAllSpells = (actor: Actor) => {
  let spellToRemove = new Array<Spell>();

  for (let i = 0; i < actor.getSpellCount(); i++) {
    const spell = actor.getNthSpell(i);

    if (spell) {
      spellToRemove.push(spell);
    }
  }

  for (let spell of spellToRemove) {
    const removeResult = actor.removeSpell(spell);
    printConsole(
      `removeResult: ${removeResult}, spellIdToRemove: ${spell
        .getFormID()
        .toString(16)}, spellName: ${spell.getName()}`,
    );
  }
};

export const learnSpells = (actor: Actor, spellsIds: Array<number>) => {
  for (let spellId of spellsIds) {
    const spell = Spell.from(Game.getFormEx(spellId));

    if (spell) {
      const addResult = actor.addSpell(spell, false);
      printConsole(
        `addResult: ${addResult}, spellIdToLearn: ${spell
          .getFormID()
          .toString(16)}, spellName: ${spell.getName()}`,
      );
    }
  }
};
