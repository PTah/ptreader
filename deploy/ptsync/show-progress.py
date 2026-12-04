#!/usr/bin/env python3
"""Показывает последние записи прогресса в базе ptsync."""
import sqlite3

c = sqlite3.connect("/var/lib/ptsync/ptsync.sqlite3")
c.row_factory = sqlite3.Row
rows = c.execute(
    "SELECT document_id, device, device_id, percentage, progress, updated_at "
    "FROM progress ORDER BY updated_at DESC LIMIT 10"
).fetchall()
if not rows:
    print("записей нет")
for r in rows:
    print(
        f"{r['document_id']:<22} {r['device']:<11} {r['device_id']:<11} "
        f"{r['percentage']:.3f} {r['progress']:<8} {r['updated_at']}"
    )
