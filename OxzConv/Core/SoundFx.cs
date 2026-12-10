// Звуковые эффекты (11_sound.md «Эффекты»): сэмплы оригинала -> покадровые потоки регистров AY.
//
// Наборы — как у OpenXcom (Mod::loadVanillaResources, Mod.cpp:2917-2953; TFTD — soundDefs в vars.rul):
// GEO.CAT (интерфейс, воздушный бой), BATTLE.CAT (бой), у TFTD ещё BATTLE2.CAT (бой под водой).
// Сэмплы: WAV (UFO SAMPLE*.CAT), DOS (UFO SOUND1/2.CAT: 6 бит 8000 Гц, 5 байт мусора в начале,
// ноль в конце), TFTD (знаковые 8 бит 11025 Гц, те же 5 и 1 байт) — SoundSet.cpp:75-290.
//
// Анализ по кадрам плеера (48.83 Гц, как у музыки): громкость — RMS кадра в логарифмическую шкалу AY
// (громкость звука нормируется по его самому громкому кадру), тон — по пику нормированной
// автокорреляции, если периодичности нет — шум с периодом по частоте переходов через ноль.
//
// Ресурс SFX (Blob, a = число наборов) — все наборы в одной странице (пакет SFX.PAK вшит в SPG перед
// GEO.PAK, в бою остаётся на месте): u8 наборов (0 GEO.CAT, 1 BATTLE.CAT, 2 BATTLE2.CAT); u16 смещение
// набора x 3 (0 — нет); набор: u8 n; u16 смещение звука i от начала блоба (0 — нет) x n; одинаковые
// звуки хранятся один раз; звук: u8 кадров; кадр — 3 байта:
//     b0 = громкость (биты 0-3) | тон (бит 4) | шум (бит 5) | биты 8-9 периода тона (6-7)
//     b1 = биты 0-7 периода тона
//     b2 = период шума (биты 0-4) | биты 10-11 периода тона (5-6)
// Ресурс SFXCONST (Blob): номера служебных звуков (Mod.cpp:1092-1122, constants) — по u8 в порядке
// SfxConstNames; #FF — нет.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace OxzConv
{
	static class SoundFx
	{
		public const double Clock = 1773400;          // AY ZX Spectrum
		public const double FrameHz = 48.83;          // кадр плеера (09 §7)
		public static int MaxFrames = 120;   // EncodeAll урезает, пока блоб не влезет в бюджет

		public static readonly string[] ConstNames = {
			"doorSound", "slidingDoorSound", "slidingDoorClose", "smallExplosion", "largeExplosion",
			"itemDrop", "itemThrow", "itemReload", "walkOffset", "flyingSound", "buttonPress",
			"windowPopup0", "windowPopup1", "windowPopup2", "ufoFire", "ufoHit", "ufoCrash", "ufoExplode",
			"interceptorHit", "interceptorExplode",
		};
		// Mod::Mod (Mod.cpp:142-164) — значения UFO по умолчанию
		static readonly int[] UfoDefaults = { 3, 20, 21, 2, 5, 38, 39, 17, 22, 15, 0, 1, 2, 3, 8, 12, 10, 11, 10, 13 };

		static readonly double[] AyLevel = { 0, .0137, .0205, .0291, .0423, .0618, .0847, .1369, .1691, .2647, .3527, .4499, .5704, .6873, .8482, 1.0 };

		public class Pcm { public double[] S; public int Rate; }

		static List<(int off, int size)> Entries(byte[] buf)
		{
			int n = BitConverter.ToInt32(buf, 0) / 8;
			var o = new List<(int, int)>();
			for (int i = 0; i < n; i++) o.Add((BitConverter.ToInt32(buf, i * 8), BitConverter.ToInt32(buf, i * 8 + 4)));
			return o;
		}

		// CatFile::load(i, false): имя (байт длины <= 56 и строка) пропускается
		static byte[] Obj(byte[] buf, (int off, int size) e)
		{
			int p = e.off;
			if (p < buf.Length && buf[p] <= 56) p += buf[p] + 1;
			int n = Math.Max(0, Math.Min(e.size, buf.Length - p));
			var d = new byte[n];
			Array.Copy(buf, p, d, 0, n);
			return d;
		}

		static Pcm Wav(byte[] d)
		{
			if (d.Length < 44 || d[0] != 'R' || d[1] != 'I' || d[2] != 'F' || d[3] != 'F') return null;
			int p = 12, rate = 11025, bits = 8, ch = 1;
			while (p + 8 <= d.Length)
			{
				string id = System.Text.Encoding.ASCII.GetString(d, p, 4);
				int sz = BitConverter.ToInt32(d, p + 4);
				if (id == "fmt ") { ch = BitConverter.ToInt16(d, p + 10); rate = BitConverter.ToInt32(d, p + 12); bits = BitConverter.ToInt16(d, p + 22); }
				else if (id == "data")
				{
					int n = Math.Min(sz, d.Length - p - 8);
					int step = (bits / 8) * Math.Max(1, ch);
					var s = new double[n / step];
					for (int i = 0; i < s.Length; i++)
						s[i] = bits == 16 ? BitConverter.ToInt16(d, p + 8 + i * step) / 32768.0 : (d[p + 8 + i * step] - 128) / 128.0;
					return new Pcm { S = s, Rate = rate };
				}
				p += 8 + sz + (sz & 1);
			}
			return null;
		}

		// DOS: 6 бит без знака, 8000 Гц; TFTD: 8 бит со знаком, 11025 Гц (5 байт в начале, ноль в конце)
		static Pcm Raw(byte[] d, bool tftd)
		{
			int n = d.Length - 6;
			if (n <= 0) return null;
			var s = new double[n];
			for (int i = 0; i < n; i++)
				s[i] = tftd ? (sbyte)d[5 + i] / 128.0 : (d[5 + i] * 4 - 128) / 128.0;
			return new Pcm { S = s, Rate = tftd ? 11025 : 8000 };
		}

		// Кадры AY звука: (громкость, тон, шум, период тона, период шума)
		public static List<(int vol, bool tone, bool noise, int tp, int np)> Analyse(Pcm p)
		{
			var o = new List<(int, bool, bool, int, int)>();
			if (p == null || p.S.Length == 0) return o;
			double L = p.Rate / FrameHz;
			int nf = (int)Math.Ceiling(p.S.Length / L);
			var rms = new double[nf];
			for (int f = 0; f < nf; f++)
			{
				int a = (int)(f * L), b = Math.Min(p.S.Length, (int)((f + 1) * L));
				double mean = 0; for (int i = a; i < b; i++) mean += p.S[i]; mean /= Math.Max(1, b - a);
				double s2 = 0; for (int i = a; i < b; i++) s2 += (p.S[i] - mean) * (p.S[i] - mean);
				rms[f] = Math.Sqrt(s2 / Math.Max(1, b - a));
			}
			double peak = rms.Max();
			if (peak < 1e-4) return o;
			for (int f = 0; f < nf && f < MaxFrames; f++)
			{
				// громкость: ближайший по логарифму уровень AY к относительной амплитуде
				double r = rms[f] / peak;
				int vol = 0;
				if (r > 0.01)
				{
					double best = 1e9;
					for (int v = 1; v < 16; v++) { double d = Math.Abs(Math.Log(AyLevel[v]) - Math.Log(r)); if (d < best) { best = d; vol = v; } }
				}
				// окно анализа — два кадра (низкие частоты), середина — этот кадр
				int a = Math.Max(0, (int)((f - 0.5) * L)), b = Math.Min(p.S.Length, (int)((f + 1.5) * L));
				int w = b - a;
				double mean = 0; for (int i = a; i < b; i++) mean += p.S[i]; mean /= Math.Max(1, w);
				int zc = 0; double prev = 0;
				for (int i = a; i < b; i++) { double v = p.S[i] - mean; if (i > a && (v >= 0) != (prev >= 0)) zc++; prev = v; }
				double zcr = zc * p.Rate / (2.0 * Math.Max(1, w));      // частота по переходам (Гц)
				int lagMin = Math.Max(2, p.Rate / 2500), lagMax = Math.Min(w / 2, p.Rate / 70);
				double e0 = 0; for (int i = a; i < b; i++) e0 += (p.S[i] - mean) * (p.S[i] - mean);
				// Пик ищется только после первого спада автокорреляции ниже нуля: у сигнала с низкими
				// частотами она высока на малых задержках, и максимум «прилипал» к краю поиска (тон ~2.8 кГц)
				double bestR = 0; int bestLag = 0;
				if (e0 > 1e-9)
				{
					bool dipped = false;
					for (int lag = 1; lag <= lagMax; lag++)
					{
						double c = 0, e1 = 0, e2 = 0;
						for (int i = a; i + lag < b; i++) { double x = p.S[i] - mean, y = p.S[i + lag] - mean; c += x * y; e1 += x * x; e2 += y * y; }
						double rr = c / Math.Sqrt(Math.Max(1e-12, e1 * e2));
						if (!dipped) { if (rr < 0) dipped = true; continue; }
						if (lag >= lagMin && rr > bestR) { bestR = rr; bestLag = lag; }
					}
				}
				bool tone = bestR >= 0.5 && bestLag > 0;
				int tp = 0, np = 0;
				if (tone)
				{
					double fr = (double)p.Rate / bestLag;
					tp = (int)Math.Round(Clock / (16 * fr));
					tp = Math.Max(1, Math.Min(4095, tp));
				}
				else
				{
					// шум AY: частота сдвига Clock / (16 · np); переходы через ноль шума — примерно её половина
					double nfq = Math.Max(200, zcr * 2);
					np = (int)Math.Round(Clock / (16 * nfq));
					np = Math.Max(1, Math.Min(31, np));
				}
				// низкий шум (гул, взрыв): шум с тоном частоты переходов — тон и шум на AY перемножаются, и
				// шипение 3.5 кГц становится рокотом
				bool mix = !tone && zcr < 1000;
				if (mix) tp = Math.Max(1, Math.Min(4095, (int)Math.Round(Clock / (16 * Math.Max(30, zcr)))));
				o.Add((vol, tone || mix, !tone, tp, np));
			}
			while (o.Count > 0 && o[o.Count - 1].Item1 == 0) o.RemoveAt(o.Count - 1);
			return o;
		}

		public static readonly string[] SetNames = { "GEO.CAT", "BATTLE.CAT", "BATTLE2.CAT" };

		// Все наборы одним блобом не больше budget байт: длина звуков урезается до первого подходящего предела
		public static byte[] EncodeAll(Dictionary<string, List<Pcm>> sets, int budget, out int maxFrames, out int nSounds,
			Func<int, int, List<(int vol, bool tone, bool noise, int tp, int np)>, List<(int vol, bool tone, bool noise, int tp, int np)>> tweak = null)
		{
			var an = new Dictionary<Pcm, List<(int vol, bool tone, bool noise, int tp, int np)>>();
			foreach (var p in sets.Values.SelectMany(l => l)) if (p != null && !an.ContainsKey(p)) an[p] = Analyse(p);
			for (maxFrames = 120; ; maxFrames -= 5)
			{
				var o = new List<byte> { (byte)SetNames.Length };
				for (int i = 0; i < SetNames.Length * 2; i++) o.Add(0);
				var where = new Dictionary<string, int>();
				nSounds = 0;
				for (int k = 0; k < SetNames.Length; k++)
				{
					if (!sets.TryGetValue(SetNames[k], out var list)) continue;
					int at = o.Count; o[1 + k * 2] = (byte)at; o[2 + k * 2] = (byte)(at >> 8);
					o.Add((byte)list.Count);
					int tab = o.Count;
					for (int i = 0; i < list.Count * 2; i++) o.Add(0);
					for (int i = 0; i < list.Count; i++)
					{
						var fr = list[i] != null ? an[list[i]].Take(maxFrames).ToList() : null;
						if (fr != null && tweak != null) fr = tweak(k, i, fr);
						if (fr == null || fr.Count == 0) continue;
						var bytes = new List<byte> { (byte)fr.Count };
						foreach (var q in fr)
						{
							bytes.Add((byte)(q.vol | (q.tone ? 0x10 : 0) | (q.noise ? 0x20 : 0) | (((q.tp >> 8) & 3) << 6)));
							bytes.Add((byte)q.tp);
							bytes.Add((byte)((q.np & 31) | (((q.tp >> 10) & 3) << 5)));
						}
						string key = Convert.ToBase64String(bytes.ToArray());
						if (!where.TryGetValue(key, out int pos)) { pos = o.Count; where[key] = pos; o.AddRange(bytes); nSounds++; }
						o[tab + i * 2] = (byte)pos; o[tab + i * 2 + 1] = (byte)(pos >> 8);
					}
				}
				if (o.Count <= budget || maxFrames <= 20) return o.ToArray();
			}
		}

		public static byte[] EncodeSet(List<List<(int vol, bool tone, bool noise, int tp, int np)>> sounds)
		{
			int n = sounds.Count;
			var o = new List<byte> { (byte)n };
			for (int i = 0; i < n * 2; i++) o.Add(0);
			for (int i = 0; i < n; i++)
			{
				var s = sounds[i];
				if (s.Count == 0) continue;
				int at = o.Count;
				o[1 + i * 2] = (byte)at; o[2 + i * 2] = (byte)(at >> 8);
				o.Add((byte)s.Count);
				foreach (var f in s)
				{
					o.Add((byte)(f.vol | (f.tone ? 0x10 : 0) | (f.noise ? 0x20 : 0) | (((f.tp >> 8) & 3) << 6)));
					o.Add((byte)f.tp);
					o.Add((byte)((f.np & 31) | (((f.tp >> 10) & 3) << 5)));
				}
			}
			return o.ToArray();
		}

		// Синтез AY для проверки на слух (WAV 22050 Гц)
		public static void Preview(string path, List<(int vol, bool tone, bool noise, int tp, int np)> s)
		{
			const int R = 22050;
			int per = (int)(R / FrameHz);
			var pcm = new byte[s.Count * per];
			double tph = 0, nph = 0; uint lfsr = 1; int nbit = 1; int k = 0;
			foreach (var f in s)
			{
				double tf = f.tone ? Clock / (16.0 * Math.Max(1, f.tp)) : 0, nf = f.noise ? Clock / (16.0 * Math.Max(1, f.np)) : 0;
				for (int i = 0; i < per; i++)
				{
					tph += tf / R; nph += nf / R;
					while (nph >= 1) { nph -= 1; nbit = (int)((lfsr ^ (lfsr >> 3)) & 1); lfsr = (lfsr >> 1) | ((uint)nbit << 16); }
					int t = f.tone ? ((tph % 1) < 0.5 ? 1 : 0) : 1, nb = f.noise ? (int)(lfsr & 1) : 1;
					double v = (t & nb) * AyLevel[f.vol];
					pcm[k++] = (byte)(128 + (v - 0.5 * AyLevel[f.vol]) * 200);
				}
			}
			using (var w = new BinaryWriter(File.Create(path)))
			{
				w.Write(System.Text.Encoding.ASCII.GetBytes("RIFF")); w.Write(36 + pcm.Length);
				w.Write(System.Text.Encoding.ASCII.GetBytes("WAVEfmt ")); w.Write(16); w.Write((short)1); w.Write((short)1);
				w.Write(R); w.Write(R); w.Write((short)1); w.Write((short)8);
				w.Write(System.Text.Encoding.ASCII.GetBytes("data")); w.Write(pcm.Length); w.Write(pcm);
			}
		}

		// Наборы звуков игры: имя набора -> PCM звуков по номерам OpenXcom
		public static Dictionary<string, List<Pcm>> LoadSets(GameFs gfs, OxcomData ox, string ruleFolder, bool tftd, out int[] consts)
		{
			var sets = new Dictionary<string, List<Pcm>>();
			consts = (int[])UfoDefaults.Clone();
			object vars = null;
			try { vars = Y.Load(ox.ReadText($"standard/{ruleFolder}/vars.rul")); } catch { }
			if (vars != null)
			{
				var c = Y.Get(vars, "constants");
				for (int i = 0; i < ConstNames.Length; i++)
				{
					string key = ConstNames[i].StartsWith("windowPopup") ? "windowPopup" : ConstNames[i];
					var v = Y.Get(c, key);
					if (v == null) continue;
					if (key == "windowPopup") { var l = Y.List(v); int k = ConstNames[i][11] - '0'; if (l != null && k < l.Count) consts[i] = Y.Int(l[k]); }
					else consts[i] = Y.Int(v);
				}
			}
			if (tftd)
			{
				if (!gfs.Has("SOUND/SAMPLE.CAT")) return sets;
				var buf = gfs.Read("SOUND/SAMPLE.CAT"); var ent = Entries(buf);
				foreach (var d in Y.List(Y.Get(vars, "soundDefs")) ?? new List<object>())
				{
					var idx = new List<int>();
					foreach (var r in Y.List(Y.Get(d, "soundRanges")) ?? new List<object>())
					{
						var rl = Y.List(r);
						for (int k = Y.Int(rl[0]); k <= Y.Int(rl[1]); k++) idx.Add(k);
					}
					foreach (var k in Y.List(Y.Get(d, "sounds")) ?? new List<object>()) idx.Add(Y.Int(k));
					sets[Y.Str(Y.Get(d, "type"))] = idx.Select(k => k < ent.Count ? Raw(Obj(buf, ent[k]), true) : null).ToList();
				}
				return sets;
			}
			string[] ids = { "GEO.CAT", "BATTLE.CAT" }, win = { "SAMPLE.CAT", "SAMPLE2.CAT" }, dos = { "SOUND2.CAT", "SOUND1.CAT" };
			for (int i = 0; i < 2; i++)
			{
				bool wav = gfs.Has("SOUND/" + win[i]);
				string f = "SOUND/" + (wav ? win[i] : dos[i]);
				if (!gfs.Has(f)) continue;
				var buf = gfs.Read(f);
				sets[ids[i]] = Entries(buf).Select(e => wav ? Wav(Obj(buf, e)) : Raw(Obj(buf, e), false)).ToList();
			}
			return sets;
		}
	}
}
