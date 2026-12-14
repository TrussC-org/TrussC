// Generate two local files with distinct dimensions and colors, without downloads.
Module.tcMakePlayerFixtures = async function() {
    try {
        for (const [name, width, height, color] of [
            ['a.webm', 32, 16, 'red'], ['b.webm', 16, 32, 'blue']]) {
            const canvas = document.createElement('canvas');
            canvas.width = width;
            canvas.height = height;
            const ctx = canvas.getContext('2d');
            ctx.fillStyle = color;
            ctx.fillRect(0, 0, width, height);
            const stream = canvas.captureStream(30);
            const recorder = new MediaRecorder(stream, {mimeType: 'video/webm;codecs=vp8'});
            const chunks = [];
            recorder.ondataavailable = event => chunks.push(event.data);
            const stopped = new Promise(resolve => { recorder.onstop = resolve; });
            recorder.start();
            // Produce frames until a two-second media timeline is available.
            await new Promise(resolve => {
                const start = performance.now();
                function frame() {
                    ctx.fillRect(0, 0, width, height);
                    if (performance.now() - start >= 2000) resolve();
                    else requestAnimationFrame(frame);
                }
                requestAnimationFrame(frame);
            });
            recorder.stop();
            await stopped;
            stream.getTracks().forEach(track => track.stop());
            // MediaRecorder writes an unknown-duration WebM stream. Supply Duration
            // in Segment Info so normalized VideoPlayer seeking has a finite timeline.
            const bytes = new Uint8Array(await new Blob(chunks).arrayBuffer());
            const info = bytes.findIndex((_, i) => {
                if (bytes[i] !== 0x15 || bytes[i + 1] !== 0x49 ||
                    bytes[i + 2] !== 0xa9 || bytes[i + 3] !== 0x66) return false;
                // Exclude the same ID inside SeekHead's SeekID reference.
                return !(bytes[i - 3] === 0x53 && bytes[i - 2] === 0xab);
            });
            if (info < 0) throw Error('WebM Segment Info missing');
            const sizeAt = info + 4;
            let sizeWidth = 1;
            while (!(bytes[sizeAt] & (0x80 >> (sizeWidth - 1)))) ++sizeWidth;
            let size = bytes[sizeAt] & ((1 << (8 - sizeWidth)) - 1);
            for (let i = 1; i < sizeWidth; ++i) size = size * 256 + bytes[sizeAt + i];
            const end = sizeAt + sizeWidth + size;
            const duration = new Uint8Array(11);
            duration.set([0x44, 0x89, 0x88]);
            new DataView(duration.buffer).setFloat64(3, 2000); // default 1 ms timecode scale
            const file = new Uint8Array(bytes.length + duration.length);
            file.set(bytes.subarray(0, end));
            file.set(duration, end);
            file.set(bytes.subarray(end), end + duration.length);
            let updatedSize = size + duration.length;
            for (let i = sizeWidth - 1; i >= 0; --i) {
                file[sizeAt + i] = updatedSize % 256;
                updatedSize = Math.floor(updatedSize / 256);
            }
            file[sizeAt] |= 0x80 >> (sizeWidth - 1);
            FS.writeFile('/' + name, file);
        }
        Module.tcPlayerFixtures = 1;
    } catch (error) {
        console.error(error);
        Module.tcPlayerFixtures = -1;
    }
};
