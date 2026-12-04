#!/usr/bin/env python3
import sqlite3

path = "/var/lib/ptsync/ptsync.sqlite3"
conn = sqlite3.connect(path)
cur = conn.execute("DELETE FROM progress WHERE document_id LIKE ?", ("tokencheck-%",))
conn.commit()
print("removed rows:", cur.rowcount)
