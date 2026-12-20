import { createContext, useContext, useEffect, type ReactNode } from 'react'

/*
 * A race opened as file B against a non-race file A takes the lead: the files
 * swap places, so the race plays as the recording and the other file is
 * compared with it, exactly as file A and file B do. Only the labels stay as
 * the files were opened: while swapped, the recording is shown as file B (its
 * colour, its letter, the second title-bar chip) and the compared file as A.
 *
 * Colours follow from the root attribute (index.css swaps --file-a and
 * --file-b); the title bar and the A/B letters read useFilesSwapped().
 */
const FilesSwappedContext = createContext(false)

export function FilesSwappedProvider({ swapped, children }: { swapped: boolean; children: ReactNode }) {
  useEffect(() => {
    const root = document.documentElement
    if (swapped) root.dataset.filesSwapped = 'true'
    else delete root.dataset.filesSwapped
    return () => { delete root.dataset.filesSwapped }
  }, [swapped])
  return <FilesSwappedContext.Provider value={swapped}>{children}</FilesSwappedContext.Provider>
}

/** The recording is labelled file B and the compared file A. */
export function useFilesSwapped(): boolean {
  return useContext(FilesSwappedContext)
}

/** The letter a file is labelled with: `recording` is the playing file. */
export function fileLetter(recording: boolean, swapped: boolean): 'A' | 'B' {
  return recording !== swapped ? 'A' : 'B'
}
