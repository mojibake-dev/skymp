// A world object known by the data its scripts carry, never by a name or a base in code (ADR-063). The game's VM
// holds each script attached to a reference as a class chain, each class with its property names and named states
// (Skyrim Platform's getScriptShapes), and the shape table laid beside papyrus-scripts.txt names each shape the
// client knows by the properties and states one chain carries (getShapeTable). Pure: the platform's two answers in,
// the shapes the reference's scripts carry out.

export interface ScriptClassShape {
  name: string;
  properties: readonly string[];
  states: readonly string[];
}

export interface ShapeRow {
  shape: string;
  properties: readonly string[];
  states: readonly string[];
}

const lowered = (chain: readonly ScriptClassShape[], pick: (c: ScriptClassShape) => readonly string[]): Set<string> => {
  const out = new Set<string>();
  chain.forEach((c) => pick(c).forEach((name) => out.add(name.toLowerCase())));
  return out;
};

// the shapes the scripts carry, each once, in the table's order: a row's shape when every property and every state
// it names sits on one script's chain (its own class or a parent), without case, as Papyrus matches names
export const shapesOf = (scripts: readonly (readonly ScriptClassShape[])[], table: readonly ShapeRow[]): string[] => {
  const chains = scripts.map((chain) => ({
    properties: lowered(chain, (c) => c.properties),
    states: lowered(chain, (c) => c.states),
  }));
  const out: string[] = [];
  table.forEach((row) => {
    const fits = chains.some((chain) =>
      row.properties.every((p) => chain.properties.has(p.toLowerCase())) &&
      row.states.every((s) => chain.states.has(s.toLowerCase())));
    if (fits && out.indexOf(row.shape) < 0) {
      out.push(row.shape);
    }
  });
  return out;
};

// The platform's two reads behind one cache: a reference's shapes kept once its scripts were read (a reference whose
// scripts the VM has not attached yet answers none and is asked again), up to `kept` references, then the cache
// starts over; the table read once. A platform without the reads knows no shape, and says so once.
export class ShapeReader {
  private table: readonly ShapeRow[] | undefined;
  private readonly answers = new Map<number, string[]>();

  constructor(
    private readonly readScripts: (formId: number) => ScriptClassShape[][],
    private readonly readTable: () => ShapeRow[],
    private readonly log: (line: string) => void,
    private readonly kept = 4096,
  ) {}

  // the shapes the reference's attached scripts carry
  shapes(formId: number): string[] {
    const known = this.answers.get(formId);
    if (known) {
      return known;
    }
    let scripts: ScriptClassShape[][] = [];
    try {
      scripts = this.readScripts(formId);
    } catch (e) {
      return [];
    }
    const out = shapesOf(scripts, this.shapeTable());
    if (scripts.length > 0) {
      if (this.answers.size >= this.kept) {
        this.answers.clear();
      }
      this.answers.set(formId, out);
    }
    return out;
  }

  private shapeTable(): readonly ShapeRow[] {
    if (this.table !== undefined) {
      return this.table;
    }
    let rows: ShapeRow[] = [];
    try {
      rows = this.readTable();
    } catch (e) {
      this.log(`no script shape known: the platform's shape table is unread (${e})`);
    }
    this.log(`script shapes known: ${rows.map((r) => r.shape).join(", ") || "none"}`);
    this.table = rows;
    return rows;
  }
}
