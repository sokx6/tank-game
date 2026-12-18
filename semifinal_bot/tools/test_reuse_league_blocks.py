"""Small in-memory fixtures for the read-only archive import."""

import sqlite3
import unittest

from reuse_league_blocks import check_inputs, compare_overlap, import_block, missing_blocks


class ReuseBlocksTest(unittest.TestCase):
    def setUp(self):
        self.db = sqlite3.connect(":memory:")
        self.addCleanup(self.db.close)
        self.db.execute("ATTACH ':memory:' AS previous")
        self.versions = ["v0", "v1", "v2", "v3"]
        self.pool = {"v2", "v3"}
        for name in ("main", "previous"):
            self.db.execute(f"""CREATE TABLE {name}.games (
                    red, blue, map_index, sweep, round_number, winner, red_hp, blue_hp,
                    ticks, seconds, details, PRIMARY KEY(red,blue,map_index))""")
        self.db.executemany("INSERT INTO previous.games VALUES (?,?,?,0,123,1,0,75,300,1,'{}')",
                            [(r,b,m) for r in self.pool for b in self.pool if r!=b for m in range(10)])
        self.db.commit()

    def blocks(self):
        return list(missing_blocks(self.db, self.versions, self.pool, size=2))

    def test_exact_inputs_only(self):
        def inputs(versions):
            hashes = {v:v for v in versions}
            return dict(versions=versions, backend="native-batch", files={"engine":"a"},
                        native_sources=hashes, native_libraries=hashes)
        small, full = inputs(sorted(self.pool)), inputs(self.versions)
        check_inputs(small, full)
        for difference in (dict(files={"engine":"b"}), dict(native_sources={}),
                           dict(native_libraries={}), dict(backend="process")):
            with self.assertRaises(ValueError):
                check_inputs(small | difference, full)

    def test_only_complete_blocks_and_use_new_round_numbers(self):
        blocks = self.blocks()
        self.assertEqual(len(blocks), 10)
        n, _, _, m = blocks[0]
        with self.db:
            self.assertEqual(import_block(self.db, blocks[0]), 2)
        self.assertEqual(self.blocks(), blocks[1:])
        self.assertEqual(self.db.execute("SELECT round_number,sweep,map_index FROM games").fetchall(),
                         [(n,m,m)]*2)
        self.assertEqual(compare_overlap(self.db), 2)
        self.db.execute("UPDATE games SET details='changed'")
        with self.assertRaises(ValueError):
            compare_overlap(self.db)
        self.db.execute("DELETE FROM games WHERE red='v2'")
        with self.assertRaisesRegex(ValueError, "Partial"):
            self.blocks()

    def test_bad_archive_rolls_back_inserted_blocks(self):
        first, second = self.blocks()[:2]
        self.db.execute("DELETE FROM previous.games WHERE map_index=? AND red='v2'", (second[-1],))
        self.db.commit()
        with self.assertRaises(ValueError), self.db:
            import_block(self.db, first)
            import_block(self.db, second)
        self.assertEqual(self.db.execute("SELECT COUNT(*) FROM games").fetchone()[0], 0)


if __name__ == "__main__":
    unittest.main()
