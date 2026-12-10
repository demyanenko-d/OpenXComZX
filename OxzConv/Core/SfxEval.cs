// Стенд сравнения разборов звуковых эффектов (11_sound.md «Эффекты: стенд»): поток регистров каждого
// способа отрисовывается точной моделью AY из Unreal (unreal/Unreal/devices/audio/sndchip.cpp
// SNDCHIP::flush: такт чипа — Clock / 8, тон — переключение каждые period тактов, шум — 17-битный регистр
// ns = (ns*2+1) ^ (((ns>>16)^(ns>>13))&1), выход — бит 16, период шума — 2·np тактов, громкость —
// VOLTAB.default.AY, смешение (тон | тон выключен) & (шум | шум выключен)) и сравнивается с оригиналом
// по кадрам плеера:
//   LSD  — логарифмическое спектральное расстояние по 24 полосам, дБ (общий уровень звука выровнен);
//   ENV  — ошибка огибающей громкости кадров, дБ;
//   CENT — ошибка спектрального центроида, октав;
//   SCORE = LSD + 0.5·ENV + 6·CENT (меньше — лучше).
// Запуск: OxzConv.exe sfxeval <каталог игры> <каталог отчёта> — report.txt и WAV лучших способов.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace OxzConv
{
	static class SfxEval
	{
		// VOLTAB.default.AY (unreal/build/oxz/Unreal.ini)
		static readonly int[] VolTab = { 0x0000, 0x0340, 0x04C0, 0x06F2, 0x0A44, 0x0F13, 0x1510, 0x227E, 0x289F, 0x414E, 0x5B21, 0x7258, 0x905E, 0xB550, 0xD7A0, 0xFFFF };

		public class Frame { public int Vol; public bool T, N; public int Tp, Np; }

		// Голоса (до трёх) — каналы A, B, C; кадр плеера — FrameHz; выход — rate, без постоянной составляющей
		public static double[] Render(List<List<(int vol, bool tone, bool noise, int tp, int np)>> voices, int rate)
		{
			double tick = SoundFx.Clock / 8, tpf = tick / SoundFx.FrameHz, tps = tick / rate;
			int nfr = voices.Count == 0 ? 0 : voices.Max(v => v.Count);
			int nout = (int)(nfr * tpf / tps) + 1;
			var y = new double[nout];
			int[] per = new int[3], cnt = new int[3], vol = new int[3];
			bool[] bit = new bool[3], ton = new bool[3], non = new bool[3];
			int fn = 2, tn = 0; uint ns = 0xFFFF; bool bitN = false;
			double acc = 0, accN = 0, nextS = tps; int si = 0; long t = 0;
			for (int f = 0; f < nfr; f++)
			{
				for (int c = 0; c < 3; c++)
				{
					vol[c] = 0; ton[c] = non[c] = false;
					if (c >= voices.Count || f >= voices[c].Count) continue;
					var q = voices[c][f];
					vol[c] = q.vol;
					if (q.tone) { ton[c] = true; per[c] = Math.Max(1, q.tp); }
					if (q.noise) { non[c] = true; fn = Math.Max(1, q.np) * 2; }
				}
				long end = (long)((f + 1) * tpf);
				for (; t < end; t++)
				{
					for (int c = 0; c < 3; c++) if (++cnt[c] >= per[c]) { cnt[c] = 0; bit[c] = !bit[c]; }
					if (++tn >= fn) { tn = 0; ns = ((ns * 2 + 1) ^ (((ns >> 16) ^ (ns >> 13)) & 1)) & 0x1FFFF; bitN = ((ns >> 16) & 1) != 0; }
					double o = 0;
					for (int c = 0; c < 3; c++)
					{
						bool on = (!ton[c] || bit[c]) && (!non[c] || bitN);
						if (on) o += VolTab[vol[c]] / 65535.0;
					}
					acc += o; accN++;
					if (t + 1 >= nextS && si < nout) { y[si++] = acc / accN; acc = 0; accN = 0; nextS += tps; }
				}
			}
			// постоянная составляющая — скользящим средним ~20 Гц (как RejectDC на выходе Unreal)
			double dc = y.Length > 0 ? y[0] : 0, a = 1 - Math.Exp(-2 * Math.PI * 20 / rate);
			for (int i = 0; i < y.Length; i++) { dc += a * (y[i] - dc); y[i] -= dc; }
			return y;
		}

		public class Score { public double Lsd, Env, Cent, Total; }

		public static Score Compare(SoundFx.Pcm orig, double[] syn)
		{
			int rate = orig.Rate;
			double L = rate / SoundFx.FrameHz;
			int nf = (int)Math.Ceiling(Math.Max(orig.S.Length, syn.Length) / L);
			var edges = SoundFx.Edges(rate);
			int w = (int)(2 * L);
			var eo = new double[nf]; var es = new double[nf];
			var po = new double[nf][]; var ps = new double[nf][];
			for (int f = 0; f < nf; f++)
			{
				int a = (int)(f * L), b = (int)((f + 1) * L);
				eo[f] = SoundFx.Rms(orig.S, Math.Min(a, orig.S.Length), Math.Min(b, orig.S.Length));
				es[f] = SoundFx.Rms(syn, Math.Min(a, syn.Length), Math.Min(b, syn.Length));
				po[f] = SoundFx.Bands(orig.S, (int)((f + 0.5) * L) - w / 2, w, rate, edges);
				ps[f] = SoundFx.Bands(syn, (int)((f + 0.5) * L) - w / 2, w, rate, edges);
			}
			double peak = eo.Max();
			var act = Enumerable.Range(0, nf).Where(f => eo[f] > peak * 0.01).ToList();   // кадры громче -40 дБ
			if (act.Count == 0) return new Score { Total = 0 };
			// общий уровень: средняя разность дБ огибающих по громким кадрам
			double g = act.Average(f => 20 * Math.Log10(eo[f] + 1e-9) - 20 * Math.Log10(es[f] + 1e-9));
			double gl = Math.Pow(10, g / 10);                    // для мощностей
			double env = 0, lsd = 0, cent = 0;
			foreach (int f in act)
			{
				env += Math.Abs(20 * Math.Log10(eo[f] + 1e-9) - (20 * Math.Log10(es[f] + 1e-9) + g));
				double to = po[f].Sum(), floor = to * 1e-4 + 1e-12, d2 = 0, co = 0, cs = 0, so = 0, ss = 0;
				for (int b = 0; b < SoundFx.NB; b++)
				{
					double x = 10 * Math.Log10(po[f][b] + floor), z = 10 * Math.Log10(ps[f][b] * gl + floor);
					d2 += (x - z) * (x - z);
					double fc = Math.Sqrt(edges[b] * edges[b + 1]);
					co += po[f][b] * fc; so += po[f][b]; cs += ps[f][b] * fc; ss += ps[f][b];
				}
				lsd += Math.Sqrt(d2 / SoundFx.NB);
				double c1 = co / Math.Max(1e-12, so), c2 = ss > 1e-12 ? cs / ss : 50;
				cent += Math.Min(4, Math.Abs(Math.Log(c1 / c2, 2)));
			}
			var r = new Score { Lsd = lsd / act.Count, Env = env / act.Count, Cent = cent / act.Count };
			r.Total = r.Lsd + 0.5 * r.Env + 6 * r.Cent;
			return r;
		}

		static void Wav(string path, double[] y, int rate)
		{
			double m = Math.Max(1e-9, y.Max(Math.Abs));
			var pcm = y.Select(v => (byte)Math.Max(0, Math.Min(255, 128 + v / m * 100))).ToArray();
			using (var wr = new BinaryWriter(File.Create(path)))
			{
				wr.Write(System.Text.Encoding.ASCII.GetBytes("RIFF")); wr.Write(36 + pcm.Length);
				wr.Write(System.Text.Encoding.ASCII.GetBytes("WAVEfmt ")); wr.Write(16); wr.Write((short)1); wr.Write((short)1);
				wr.Write(rate); wr.Write(rate); wr.Write((short)1); wr.Write((short)8);
				wr.Write(System.Text.Encoding.ASCII.GetBytes("data")); wr.Write(pcm.Length); wr.Write(pcm);
			}
		}

		public delegate List<List<(int vol, bool tone, bool noise, int tp, int np)>> Method(SoundFx.Pcm p);

		public static int Run(string gameDir, string outDir)
		{
			var gfs = new GameFs(gameDir);
			string game = gfs.DetectGame();
			var ox = new OxcomData(null);
			var sets = SoundFx.LoadSets(gfs, ox, game == "TFTD" ? "xcom2" : "xcom1", game == "TFTD", out var consts);
			SoundFx.SetNorm(sets.Values.SelectMany(l => l));
			Directory.CreateDirectory(outDir);
			var methods = new List<(string name, Method m)>
			{
				("old", p => new List<List<(int, bool, bool, int, int)>> { SoundFx.AnalyseOld(p) }),
				("v1", p => new List<List<(int, bool, bool, int, int)>> { SoundFx.Analyse(p) }),
				("v2", SoundFx.AnalyseV),
				("v3", SoundFx.AnalyseX),
			};
			var rep = new List<string>();
			var sum = new double[methods.Count, 4]; int cnt = 0;
			var seen = new HashSet<SoundFx.Pcm>();
			rep.Add($"{"sound",-16}" + string.Concat(methods.Select(m => $" | {m.name,-24}")));
			foreach (var kv in sets)
				for (int i = 0; i < kv.Value.Count; i++)
				{
					var p = kv.Value[i];
					if (p == null || !seen.Add(p)) continue;
					string name = kv.Key.Replace(".CAT", "") + "_" + i.ToString("D3");
					var line = $"{name,-16}";
					double best = 1e9; int bi = 0; double[] by = null;
					for (int k = 0; k < methods.Count; k++)
					{
						var v = methods[k].m(p);
						var y = Render(v, p.Rate);
						var s = Compare(p, y);
						sum[k, 0] += s.Lsd; sum[k, 1] += s.Env; sum[k, 2] += s.Cent; sum[k, 3] += s.Total;
						line += $" | {s.Lsd,5:F1} {s.Env,4:F1} {s.Cent,4:F2} ={s.Total,5:F1}";
						if (s.Total < best) { best = s.Total; bi = k; by = y; }
					}
					rep.Add(line + "  best " + methods[bi].name);
					if (name.StartsWith("GEO", StringComparison.Ordinal) && by != null) Wav(Path.Combine(outDir, name + "_" + methods[bi].name + ".wav"), by, p.Rate);
					cnt++;
				}
			rep.Add("");
			rep.Add($"среднее по {cnt} звукам (LSD дБ, ENV дБ, CENT окт, SCORE):");
			for (int k = 0; k < methods.Count; k++)
				rep.Add($"  {methods[k].name,-6} LSD {sum[k, 0] / cnt,5:F2}  ENV {sum[k, 1] / cnt,5:F2}  CENT {sum[k, 2] / cnt,5:F3}  SCORE {sum[k, 3] / cnt,6:F2}");
			File.WriteAllLines(Path.Combine(outDir, "report.txt"), rep);
			foreach (var l in rep.Skip(rep.Count - methods.Count - 2)) Console.WriteLine(l);
			return 0;
		}
	}
}
