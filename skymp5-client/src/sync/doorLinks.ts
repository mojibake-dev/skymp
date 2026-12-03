// A granted cell's load doors, asked for their links at the grant (HostService.askDoorLinks): the cell's door
// references by index, the game-file ones alone (a server copy's id is no load door of the game files), in batches
// the platform's link poll takes at once (PuppetApi::PollLinkedDoors reads at most 256 a call).
export const LINK_POLL_MOST = 256;
const LAST_GAME_FILE_ID = 0xfeffffff;

// the cell's `count` doors by `idAt` (0 for none at that index), as the batches to ask
export const doorLinkBatches = (count: number, idAt: (i: number) => number, most: number = LINK_POLL_MOST): number[][] => {
  const ids: number[] = [];
  for (let i = 0; i < count; i++) {
    const id = idAt(i);
    if (id > 0 && id <= LAST_GAME_FILE_ID) {
      ids.push(id);
    }
  }
  const out: number[][] = [];
  for (let i = 0; i < ids.length; i += most) {
    out.push(ids.slice(i, i + most));
  }
  return out;
};
