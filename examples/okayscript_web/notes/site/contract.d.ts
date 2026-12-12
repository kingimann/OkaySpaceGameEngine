// Generated from OkayScript types by okay.json.typescript. Do not edit; change the OkayScript types.
export interface Note {
  id: number;
  title: string;
  text: string;
  done: boolean;
}
export interface NoteInput {
  title: string;
  text: string;
  done: boolean;
}
export interface NoteList {
  notes: Note[];
  count: number;
}
export interface ApiError {
  error: string;
}

