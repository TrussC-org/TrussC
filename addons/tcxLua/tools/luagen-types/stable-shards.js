// Committed assignments never move. Keep removed names so reintroducing a type
// restores its shard; only unseen names are assigned to the lightest live shard.
const SHARDS = 16;
// Baseline largest payload: 26,723 bytes. Warn at >10% growth, or a largest
// payload >1.5 times the mean. Bytes proxy template load, not measured RSS.
const MAX_SHARD_BYTES = Math.floor(26723 * 1.1);
const MAX_MEAN_RATIO = 1.5;
const compareNames = (a, b) => a.name < b.name ? -1 : a.name > b.name ? 1 : 0;

function assignBlocks(blocks, committed) {
    const assignments = { ...committed };
    for (const [name, shard] of Object.entries(assignments)) {
        if (!Number.isInteger(shard) || shard < 0 || shard >= SHARDS) {
            throw new Error(`Invalid shard assignment for ${name}: ${shard}`);
        }
    }
    const buckets = Array.from({ length: SHARDS }, () => ({ size: 0, parts: [] }));
    const names = new Set();
    const pending = [];
    const add = (block, shard) => {
        buckets[shard].parts.push(block);
        buckets[shard].size += Buffer.byteLength(block.code, 'utf8');
    };
    for (const block of blocks) {
        if (names.has(block.name)) throw new Error(`Duplicate shard key: ${block.name}`);
        names.add(block.name);
        if (Object.hasOwn(assignments, block.name)) add(block, assignments[block.name]);
        else pending.push(block);
    }
    // JavaScript lexical ordering avoids OS/locale-dependent collation and input order.
    for (const block of pending.sort(compareNames)) {
        let shard = 0;
        for (let i = 1; i < SHARDS; i++) {
            if (buckets[i].size < buckets[shard].size) shard = i;
        }
        Object.defineProperty(assignments, block.name, { value: shard, enumerable: true });
        add(block, shard);
    }
    for (const bucket of buckets) bucket.parts.sort(compareNames);
    return { buckets, assignments, added: pending.length };
}

function shardStats(buckets) {
    const sizes = buckets.map(b => b.size);
    const largest = Math.max(...sizes);
    const smallest = Math.min(...sizes);
    const mean = sizes.reduce((a, b) => a + b, 0) / SHARDS;
    return { largest, smallest, mean,
        warning: largest > MAX_SHARD_BYTES || largest > mean * MAX_MEAN_RATIO };
}

module.exports = { SHARDS, MAX_SHARD_BYTES, MAX_MEAN_RATIO, assignBlocks, shardStats };
