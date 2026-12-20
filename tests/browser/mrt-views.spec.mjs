import { test, expect } from '@playwright/test';
import { NvnReplayer } from '../../runtime/web/nvn-replay.js';

test('distinct subresource views of one allocation stay separate MRT slots', () => {
  const replay = new NvnReplayer({ getManifest: () => ({ shaders: {} }) });
  const desc = (layer) => ({ guest: 0x1000, width: 16, height: 16, depth: 6,
    format: 0x3f, target: 8, levels: 5, samples: 1, view: { baseLevel: 0, minLayer: layer } });
  replay.textureDesc = (_h, serial) => desc(serial - 1);
  // Six cube faces rendered in one pass must remain six attachments.
  expect(replay.targetSlots([1, 2, 3, 4, 5, 6])).toEqual([1, 2, 3, 4, 5, 6]);
  // The same subresource cannot be attached twice.
  expect(replay.targetSlots([1, 1])).toEqual([1, null]);
});
