-- ChordEngine preset packs: EDM Anthems, Deep House Keys, Future Bass Feels,
-- Retro Nights and Soulful Keys (released with ChordEngine 0.6.0).
-- Same shape as the stock and test pack rows in 20261018120000. Upload each
-- file byte-for-byte to the private `chordengine-packs` bucket at its
-- storage_path before releasing (the plug-in checks sha256 and size_bytes).
INSERT INTO public.chordengine_preset_packs
  (slug, name, description, version, preset_count, is_stock, status, sort_order, storage_path, sha256, size_bytes)
VALUES
  ('chordengine-edm-anthems', 'EDM Anthems',
   'Big-room, progressive house, trance, future bass and dance-pop progressions from twenty years of dance floors, rebuilt as ChordEngine presets. White keys from C play each progression in order; black keys add colour chords. Low octaves give power and triad versions for drops, high octaves richer and airy versions. Presets are written for the Minor scale; a name ending in a scale, e.g. (Major), is written for that scale.',
   '1.0.0', 29, false, 'released', 30, 'chordengine-edm-anthems/1.0.0/chordengine-edm-anthems.json',
   'c6a737ea44ddfb0f6f6952a204da15427e4a23017cdec38196d2a7faf215afcf', 10992),
  ('chordengine-deep-house-keys', 'Deep House Keys',
   'Late-night deep house chords: minor sevenths and ninths, lounge piano turns and warm suspended pads. White keys from C play each progression in order; black keys add colour chords. Low octaves give open-fifth and triad versions, high octaves richer and airy versions. Presets are written for the Minor scale; a name ending in a scale, e.g. (Major), is written for that scale.',
   '1.0.0', 14, false, 'released', 40, 'chordengine-deep-house-keys/1.0.0/chordengine-deep-house-keys.json',
   '722a237e28c5e5aafcc93fec0fc03e7d6bc059fb697d2ea690e644bf6f80ce25', 5579),
  ('chordengine-future-bass-feels', 'Future Bass Feels',
   'Bright, emotional future bass and melodic pop chords: lush ninths, sus chords and tropical lifts. White keys from C play each progression in order; black keys add colour chords. Low octaves give open-fifth and triad versions, high octaves richer and airy versions. Presets are written for the Minor scale; a name ending in a scale, e.g. (Major), is written for that scale.',
   '1.0.0', 15, false, 'released', 50, 'chordengine-future-bass-feels/1.0.0/chordengine-future-bass-feels.json',
   'c6af62f1e95e1fb94b3440464f53169cfd3445d5cd85e86d2018f296b345b131', 5929),
  ('chordengine-retro-nights', 'Retro Nights',
   'Synthwave and retro pop chords: major sevenths, sus2 pads and night-drive lifts. White keys from C play each progression in order; black keys add colour chords. Low octaves give open-fifth and triad versions, high octaves richer and airy versions. Presets are written for the Minor scale; a name ending in a scale, e.g. (Major), is written for that scale.',
   '1.0.0', 12, false, 'released', 60, 'chordengine-retro-nights/1.0.0/chordengine-retro-nights.json',
   '46104f6fa38920f9bfc6b89629fa5613dff57849d9d742aed713cb1618382d80', 4893),
  ('chordengine-soulful-keys', 'Soulful Keys',
   'Smooth seventh-chord keys for soul, R&B and lounge: rich minor sevenths, major sevenths and gentle turnarounds. White keys from C play each progression in order; black keys add colour chords. Low octaves give open-fifth and triad versions, high octaves richer and airy versions. Presets are written for the Minor scale; a name ending in a scale, e.g. (Major), is written for that scale.',
   '1.0.0', 12, false, 'released', 70, 'chordengine-soulful-keys/1.0.0/chordengine-soulful-keys.json',
   '18b651b047191d73e2d004d90364628ead14dd46d117f22f07009aeba4e1b2b9', 4902)
ON CONFLICT (slug) DO NOTHING;
