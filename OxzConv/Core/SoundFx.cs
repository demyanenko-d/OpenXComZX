// Звуковые эффекты (11_sound.md «Эффекты»): сэмплы оригинала -> покадровые потоки регистров AY.
//
// Наборы — как у OpenXcom (Mod::loadVanillaResources, Mod.cpp:2917-2953; TFTD — soundDefs в vars.rul):
// GEO.CAT (интерфейс, воздушный бой), BATTLE.CAT (бой), у TFTD ещё BATTLE2.CAT (бой под водой).
// Сэмплы: WAV (UFO SAMPLE*.CAT), DOS (UFO SOUND1/2.CAT: 6 бит 8000 Гц, 5 байт мусора в начале,
// ноль в конце), TFTD (знаковые 8 бит 11025 Гц, те же 5 и 1 байт) — SoundSet.cpp:75-290.
//
// Разбор по кадрам плеера (48.83 Гц, как у музыки) — подбор через синтез по спектру (Analyse ниже):
// каждому кадру — звучание канала AY (тон, шум или их произведение) с ближайшей формой спектра по 24
// полосам и громкость по энергии кадра; нормировка громкости — общая на все звуки (2026-12-10; прежний
// разбор — автокорреляция и переходы через ноль — давал гул вместо щелчков).
//
// Ресурс SFX (Blob, a = число наборов) — несколько страниц подряд (пакет SFX.PAK вшит в SPG перед
// GEO.PAK, в бою остаётся на месте; поток голоса может идти через границу страниц — sfx_s.s sx_rd): u8
// наборов (0 GEO.CAT, 1 BATTLE.CAT, 2 BATTLE2.CAT); u16 смещение набора x 3 (0 — нет); набор: u8 n; u16
// смещение звука i от начала блоба (0 — нет) x n; одинаковые звуки хранятся один раз; звук: u8 голосов
// (1..3, каждый — свой канал AY; первый — самый длинный, на общем AY звучит только он), голос: u8 кадров
// и кадры; кадр — 3 байта:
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

		internal static readonly double[] AyLevel = { 0, .0137, .0205, .0291, .0423, .0618, .0847, .1369, .1691, .2647, .3527, .4499, .5704, .6873, .8482, 1.0 };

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

		// ---------------------------------------------------------------- разбор: подбор через синтез
		// Кадр сэмпла (окно Ханна на два кадра плеера, БПФ 512) сворачивается в 24 полосы по логарифму частоты
		// (80 Гц .. Найквист). Для каждой частоты дискретизации заранее моделируется словарь звучаний одного
		// канала AY — прямоугольный тон (частоты от 60 Гц до 5 кГц по логарифму), шум (31 период), тон,
		// перемноженный с шумом (AY складывает их логическим И) — и считаются те же полосы. Кадр получает
		// звучание с ближайшей формой спектра (расстояние логарифмов полос, взвешенное долей энергии полосы
		// оригинала, без общего уровня), громкость — по энергии кадра с поправкой на громкость звучания;
		// нормировка — общая на все звуки (NormRms), соотношение громкостей — как у оригинала. Гистерезис:
		// прежнее звучание остаётся, если оно почти не хуже (иначе тембр дрожит от кадра к кадру).
		internal const int NB = 24, NFFT = 512;
		public static double NormRms = 0;     // самый громкий кадр всех звуков (SetNorm)

		class Cand { public bool T, N; public int Tp, Np; public double[] Lb; public double Rms; }
		static readonly Dictionary<int, List<Cand>> dict = new Dictionary<int, List<Cand>>();

		internal static double[] Edges(int rate)
		{
			var e = new double[NB + 1];
			double lo = 80, hi = rate * 0.47;
			for (int b = 0; b <= NB; b++) e[b] = lo * Math.Pow(hi / lo, (double)b / NB);
			return e;
		}

		static void Fft(double[] re, double[] im)
		{
			int n = re.Length;
			for (int i = 1, j = 0; i < n; i++)
			{
				int bit = n >> 1;
				for (; (j & bit) != 0; bit >>= 1) j ^= bit;
				j ^= bit;
				if (i < j) { double t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
			}
			for (int len = 2; len <= n; len <<= 1)
			{
				double ang = -2 * Math.PI / len, wr = Math.Cos(ang), wi = Math.Sin(ang);
				for (int i = 0; i < n; i += len)
				{
					double cr = 1, ci = 0;
					for (int k = 0; k < len / 2; k++)
					{
						double ur = re[i + k], ui = im[i + k];
						double vr = re[i + k + len / 2] * cr - im[i + k + len / 2] * ci, vi = re[i + k + len / 2] * ci + im[i + k + len / 2] * cr;
						re[i + k] = ur + vr; im[i + k] = ui + vi; re[i + k + len / 2] = ur - vr; im[i + k + len / 2] = ui - vi;
						double nr = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = nr;
					}
				}
			}
		}

		// Энергия полос куска x[a..a+w) (окно Ханна, без постоянной составляющей)
		internal static double[] Bands(double[] x, int a, int w, int rate, double[] edges)
		{
			var re = new double[NFFT]; var im = new double[NFFT];
			double mean = 0; int cnt = 0;
			for (int i = 0; i < w; i++) if (a + i >= 0 && a + i < x.Length) { mean += x[a + i]; cnt++; }
			mean /= Math.Max(1, cnt);
			int m = Math.Min(w, NFFT);
			for (int i = 0; i < m; i++)
			{
				int k = a + i;
				double v = k >= 0 && k < x.Length ? x[k] - mean : 0;
				re[i] = v * (0.5 - 0.5 * Math.Cos(2 * Math.PI * i / (m - 1)));
			}
			Fft(re, im);
			var p = new double[NB];
			for (int k = 1; k < NFFT / 2; k++)
			{
				double f = (double)k * rate / NFFT, pw = re[k] * re[k] + im[k] * im[k];
				for (int b = 0; b < NB; b++) if (f >= edges[b] && f < edges[b + 1]) { p[b] += pw; break; }
			}
			return p;
		}

		static double[] LogB(double[] p) { var l = new double[NB]; for (int b = 0; b < NB; b++) l[b] = Math.Log10(p[b] + 1e-9); return l; }

		// Звучание канала AY уровнем 1: тон и шум, как в Preview; выход — с частотой rate, со сглаживанием
		// по 8 подотсчётам (как ФНЧ перед дискретизацией)
		static double[] Simulate(bool t, bool n, int tp, int np, int rate, int len)
		{
			var y = new double[len];
			double tf = t ? Clock / (16.0 * tp) : 0, nf = n ? Clock / (16.0 * np) : 0, tph = 0, nph = 0;
			uint lfsr = 1;
			const int OS = 8;
			for (int i = 0; i < len; i++)
			{
				double acc = 0;
				for (int s = 0; s < OS; s++)
				{
					tph += tf / (rate * OS); nph += nf / (rate * OS);
					while (nph >= 1) { nph -= 1; uint bit = (lfsr ^ (lfsr >> 3)) & 1; lfsr = (lfsr >> 1) | (bit << 16); }
					int tv = t ? ((tph % 1) < 0.5 ? 1 : 0) : 1, nv = n ? (int)(lfsr & 1) : 1;
					acc += tv & nv;
				}
				y[i] = acc / OS;
			}
			return y;
		}

		static List<Cand> Dict(int rate)
		{
			if (dict.TryGetValue(rate, out var l)) return l;
			l = new List<Cand>();
			var edges = Edges(rate);
			int w = (int)(2 * rate / FrameHz), len = rate / 2;
			void Add(bool t, bool n, int tp, int np)
			{
				var y = Simulate(t, n, tp, np, rate, len);
				var acc = new double[NB]; int k = 0;
				for (int a = 0; a + w <= len; a += w / 2, k++) { var p = Bands(y, a, w, rate, edges); for (int b = 0; b < NB; b++) acc[b] += p[b]; }
				for (int b = 0; b < NB; b++) acc[b] /= Math.Max(1, k);
				double mean = y.Average(), r = Math.Sqrt(y.Select(v => (v - mean) * (v - mean)).Average());
				l.Add(new Cand { T = t, N = n, Tp = tp, Np = np, Lb = LogB(acc), Rms = r });
			}
			var tps = new List<int>();
			for (int i = 0; i < 96; i++)
			{
				double fq = 60 * Math.Pow(5000.0 / 60, i / 95.0);
				int tp = Math.Max(1, Math.Min(4095, (int)Math.Round(Clock / (16 * fq))));
				if (!tps.Contains(tp)) tps.Add(tp);
			}
			foreach (int tp in tps) Add(true, false, tp, 0);
			for (int np = 1; np <= 31; np++) Add(false, true, 0, np);
			for (int i = 0; i < tps.Count; i += 4)
				for (int np = 1; np <= 31; np += 2) Add(true, true, tps[i], np);
			dict[rate] = l;
			return l;
		}

		internal static double Rms(double[] x, int a, int b)
		{
			double mean = 0; for (int i = a; i < b; i++) mean += x[i]; mean /= Math.Max(1, b - a);
			double s2 = 0; for (int i = a; i < b; i++) s2 += (x[i] - mean) * (x[i] - mean);
			return Math.Sqrt(s2 / Math.Max(1, b - a));
		}

		// Общая нормировка: самый громкий кадр всех звуков
		public static void SetNorm(IEnumerable<Pcm> all)
		{
			NormRms = 0;
			foreach (var p in all)
			{
				if (p == null) continue;
				double L = p.Rate / FrameHz;
				for (int a = 0; a < p.S.Length; a += (int)L) NormRms = Math.Max(NormRms, Rms(p.S, a, Math.Min(p.S.Length, a + (int)L)));
			}
		}

		// Кадры AY звука: (громкость, тон, шум, период тона, период шума)
		public static List<(int vol, bool tone, bool noise, int tp, int np)> Analyse(Pcm p)
		{
			var o = new List<(int, bool, bool, int, int)>();
			if (p == null || p.S.Length == 0) return o;
			double L = p.Rate / FrameHz;
			int nf = (int)Math.Ceiling(p.S.Length / L);
			double norm = NormRms > 0 ? NormRms : Enumerable.Range(0, nf).Max(f => Rms(p.S, (int)(f * L), Math.Min(p.S.Length, (int)((f + 1) * L))));
			if (norm < 1e-4) return o;
			var cands = Dict(p.Rate);
			var edges = Edges(p.Rate);
			int w = (int)(2 * L);
			Cand prev = null;
			for (int f = 0; f < nf && f < MaxFrames; f++)
			{
				int a = (int)(f * L), b = Math.Min(p.S.Length, (int)((f + 1) * L));
				double r = Rms(p.S, a, b) / norm;           // 1 — самый громкий кадр всех звуков
				if (r < 0.012) { o.Add((0, false, false, 0, 0)); prev = null; continue; }
				var pb = Bands(p.S, (int)((f + 0.5) * L) - w / 2, w, p.Rate, edges);
				double tot = pb.Sum();
				var lo = LogB(pb);
				var wt = new double[NB];
				for (int k = 0; k < NB; k++) wt[k] = Math.Sqrt(pb[k] / Math.Max(1e-12, tot));
				double ws = wt.Sum();
				double Dist(Cand c)
				{
					double g = 0; for (int k = 0; k < NB; k++) g += wt[k] * (lo[k] - c.Lb[k]); g /= Math.Max(1e-9, ws);
					double d = 0; for (int k = 0; k < NB; k++) { double e = lo[k] - c.Lb[k] - g; d += wt[k] * e * e; }
					return d / Math.Max(1e-9, ws);
				}
				Cand best = null; double bd = 1e18;
				foreach (var c in cands) { double d = Dist(c); if (d < bd) { bd = d; best = c; } }
				if (prev != null && Dist(prev) <= bd * 1.25 + 0.01) best = prev;
				prev = best;
				// громкость: выход звучания уровнем 1 — best.Rms; самому громкому кадру (r = 1) — как тону уровня 15
				double want = r * 0.5 / Math.Max(1e-6, best.Rms);
				int vol = 0; double dv = 1e9;
				for (int v = 1; v < 16; v++) { double d = Math.Abs(Math.Log(AyLevel[v]) - Math.Log(Math.Min(1.0, want))); if (d < dv) { dv = d; vol = v; } }
				o.Add((vol, best.T, best.N, best.T ? best.Tp : 0, best.N ? best.Np : 0));
			}
			while (o.Count > 0 && o[o.Count - 1].Item1 == 0) o.RemoveAt(o.Count - 1);
			return o;
		}

		// ---------------------------------------------------------------- разбор на голоса (до трёх каналов AY)
		// Кадр (окно Ханна на два кадра плеера, БПФ 512) раскладывается жадно, как matching pursuit: голос-тон —
		// сильнейший пик остатка (частота — параболой по трём бинам), у прямоугольника AY вычитаются и нечётные
		// гармоники 3f, 5f (мощность 1/9, 1/25); голос-шум — если в остатке нет выраженного пика и шума ещё нет
		// (генератор шума у AY один), период — по форме остатка в 24 полосах (словарь Dict). Уровни
		// калиброваны моделированием AY (мощность главного лепестка тона и вся мощность шума уровня 1) и
		// нормированы общей громкостью всех звуков (NormRms). Голоса кадра сопоставляются с прежними по
		// ближайшей частоте — канал не прыгает между составляющими.
		public const int MaxVoices = 3;
		static readonly Dictionary<int, (double tone, double[] noise)> calib = new Dictionary<int, (double, double[])>();

		static double[] Power(double[] x, int a, int w)
		{
			var re = new double[NFFT]; var im = new double[NFFT];
			double mean = 0; int cnt = 0;
			for (int i = 0; i < w; i++) if (a + i >= 0 && a + i < x.Length) { mean += x[a + i]; cnt++; }
			mean /= Math.Max(1, cnt);
			int m = Math.Min(w, NFFT);
			for (int i = 0; i < m; i++)
			{
				int k = a + i;
				re[i] = (k >= 0 && k < x.Length ? x[k] - mean : 0) * (0.5 - 0.5 * Math.Cos(2 * Math.PI * i / (m - 1)));
			}
			Fft(re, im);
			var p = new double[NFFT / 2];
			for (int k = 1; k < NFFT / 2; k++) p[k] = re[k] * re[k] + im[k] * im[k];
			return p;
		}

		static (double tone, double[] noise) Calib(int rate)
		{
			if (calib.TryGetValue(rate, out var c)) return c;
			int w = (int)(2 * rate / FrameHz);
			double fq = rate / 8.0;                                  // тон в середине полосы
			int tp = Math.Max(1, (int)Math.Round(Clock / (16 * fq)));
			var y = Simulate(true, false, tp, 0, rate, w * 4);
			var p = Power(y, w, w);
			int kp = 1; for (int k = 2; k < p.Length - 1; k++) if (p[k] > p[kp]) kp = k;
			double tone = 0; for (int k = Math.Max(1, kp - 2); k <= Math.Min(p.Length - 1, kp + 2); k++) tone += p[k];
			var noise = new double[32];
			for (int np = 1; np <= 31; np++)
			{
				var yn = Simulate(false, true, 0, np, rate, w * 6);
				double sum = 0; for (int r = 0; r < 4; r++) sum += Power(yn, w + r * w / 2, w).Sum();
				noise[np] = sum / 4;
			}
			c = (tone, noise);
			calib[rate] = c;
			return c;
		}

		public static List<List<(int vol, bool tone, bool noise, int tp, int np)>> AnalyseV(Pcm p)
		{
			var vo = new List<List<(int, bool, bool, int, int)>>();
			for (int v = 0; v < MaxVoices; v++) vo.Add(new List<(int, bool, bool, int, int)>());
			if (p == null || p.S.Length == 0) return vo;
			double L = p.Rate / FrameHz;
			int nf = (int)Math.Ceiling(p.S.Length / L);
			double norm = NormRms > 0 ? NormRms : Enumerable.Range(0, nf).Max(f => Rms(p.S, (int)(f * L), Math.Min(p.S.Length, (int)((f + 1) * L))));
			if (norm < 1e-4) return vo;
			var cl = Calib(p.Rate);
			var edges = Edges(p.Rate);
			var nz = Dict(p.Rate).Where(c => c.N && !c.T).ToList();
			int w = (int)(2 * L);
			double binHz = (double)p.Rate / NFFT;
			var pf = new double[MaxVoices];                            // частота голоса в прошлом кадре (0 — молчал, -1 — шум)
			int VolOf(double level)
			{
				if (level < 0.012) return 0;
				int vol = 0; double dv = 1e9;
				for (int v = 1; v < 16; v++) { double d = Math.Abs(Math.Log(AyLevel[v]) - Math.Log(Math.Min(1.0, level))); if (d < dv) { dv = d; vol = v; } }
				return vol;
			}
			for (int f = 0; f < nf && f < MaxFrames; f++)
			{
				int a = (int)(f * L), b = Math.Min(p.S.Length, (int)((f + 1) * L));
				var fr = new (int, bool, bool, int, int)[MaxVoices];
				double r = Rms(p.S, a, b) / norm;
				var comps = new List<(double fq, double lvl, int np)>();   // fq > 0 — тон, np > 0 — шум
				if (r >= 0.012)
				{
					var P = Power(p.S, (int)((f + 0.5) * L) - w / 2, w);
					double E = P.Sum(), Rs = E;
					var R = (double[])P.Clone();
					int kmin = Math.Max(2, (int)(50 / binHz)), kmax = P.Length - 3;
					bool noiseUsed = false;
					for (int v = 0; v < MaxVoices && Rs > 0.08 * E; v++)
					{
						int kp = -1;
						for (int k = kmin; k <= kmax; k++)
							if (R[k] >= R[k - 1] && R[k] >= R[k + 1] && (kp < 0 || R[k] > R[kp])) kp = k;
						double pt = 0;
						if (kp > 0) for (int k = kp - 2; k <= kp + 2; k++) pt += R[k];
						if (kp > 0 && pt >= 0.3 * Rs)
						{
							double y0 = Math.Log(R[kp - 1] + 1e-12), y1 = Math.Log(R[kp] + 1e-12), y2 = Math.Log(R[kp + 1] + 1e-12);
							double den = y0 - 2 * y1 + y2, off = Math.Abs(den) > 1e-9 ? 0.5 * (y0 - y2) / den : 0;
							double fq = (kp + Math.Max(-0.5, Math.Min(0.5, off))) * binHz;
							comps.Add((fq, Math.Sqrt(pt / cl.tone), 0));
							for (int h = 1; h <= 5; h += 2)              // прямоугольник: 1, 3, 5 гармоники
							{
								int kh = (int)Math.Round(fq * h / binHz);
								if (kh + 2 >= R.Length) break;
								double take = pt / (h * h);
								for (int k = kh - 2; k <= kh + 2; k++) { double d = Math.Min(R[k], take * (k == kh ? 0.5 : 0.125)); R[k] -= d; }
							}
						}
						else if (!noiseUsed)
						{
							var bs = new double[NB];
							for (int k = 1; k < R.Length; k++) { double fqk = k * binHz; for (int bb = 0; bb < NB; bb++) if (fqk >= edges[bb] && fqk < edges[bb + 1]) { bs[bb] += R[k]; break; } }
							var lo = LogB(bs); double tot = bs.Sum();
							var wt = bs.Select(x => Math.Sqrt(x / Math.Max(1e-12, tot))).ToArray(); double ws = wt.Sum();
							Cand best = null; double bd = 1e18;
							foreach (var c in nz)
							{
								double g = 0; for (int k = 0; k < NB; k++) g += wt[k] * (lo[k] - c.Lb[k]); g /= Math.Max(1e-9, ws);
								double d = 0; for (int k = 0; k < NB; k++) { double e = lo[k] - c.Lb[k] - g; d += wt[k] * e * e; }
								if (d < bd) { bd = d; best = c; }
							}
							comps.Add((0, Math.Sqrt(Rs / cl.noise[best.Np]), best.Np));
							noiseUsed = true;
							Array.Clear(R, 0, R.Length);
						}
						else break;
						Rs = R.Sum();
					}
				}
				// по голосам: шум — туда, где он был; тон — к ближайшей прежней частоте, иначе в свободный
				var slot = new int[comps.Count];
				var used = new bool[MaxVoices];
				for (int c = 0; c < comps.Count; c++) slot[c] = -1;
				for (int c = 0; c < comps.Count; c++)
				{
					int bs = -1; double bd = 1e9;
					for (int v = 0; v < MaxVoices; v++)
					{
						if (used[v]) continue;
						double d = comps[c].np > 0 ? (pf[v] < 0 ? 0 : 1e6) : pf[v] > 0 ? Math.Abs(Math.Log(comps[c].fq / pf[v])) : 1e6;
						if (d < bd) { bd = d; bs = v; }
					}
					if (bd > 0.3 && comps[c].np == 0 || bd > 0.5) { bs = -1; for (int v = 0; v < MaxVoices; v++) if (!used[v] && pf[v] == 0) { bs = v; break; } }
					if (bs < 0) for (int v = 0; v < MaxVoices; v++) if (!used[v]) { bs = v; break; }
					slot[c] = bs; used[bs] = true;
				}
				var npf = new double[MaxVoices];
				for (int c = 0; c < comps.Count; c++)
				{
					var q = comps[c];
					double lvl = q.lvl / (2 * norm);
					int vol = VolOf(lvl);
					if (vol == 0) continue;
					if (q.np > 0) { fr[slot[c]] = (vol, false, true, 0, q.np); npf[slot[c]] = -1; }
					else
					{
						int tp = Math.Max(1, Math.Min(4095, (int)Math.Round(Clock / (16 * q.fq))));
						fr[slot[c]] = (vol, true, false, tp, 0); npf[slot[c]] = q.fq;
					}
				}
				pf = npf;
				for (int v = 0; v < MaxVoices; v++) vo[v].Add(fr[v]);
			}
			foreach (var l in vo) while (l.Count > 0 && l[l.Count - 1].Item1 == 0) l.RemoveAt(l.Count - 1);
			while (vo.Count > 1 && vo[vo.Count - 1].Count == 0) vo.RemoveAt(vo.Count - 1);
			// голос 0 — самый длинный (на общем AY звучит только он)
			vo.Sort((x, y) => y.Count.CompareTo(x.Count));
			return vo;
		}

		// Превью голосов вместе (WAV 22050 Гц)
		public static void PreviewV(string path, List<List<(int vol, bool tone, bool noise, int tp, int np)>> vo)
		{
			const int R = 22050;
			int per = (int)(R / FrameHz), n = vo.Max(v => v.Count);
			var mix = new double[n * per];
			int shared = 0;                                      // период шума — общий на голоса
			for (int fI = 0; fI < n; fI++) foreach (var v in vo) if (fI < v.Count && v[fI].noise) shared = v[fI].np;
			foreach (var v in vo)
			{
				double tph = 0, nph = 0; uint lfsr = 1;
				for (int fI = 0; fI < v.Count; fI++)
				{
					var q = v[fI];
					double tf = q.tone ? Clock / (16.0 * Math.Max(1, q.tp)) : 0, nfq = q.noise ? Clock / (16.0 * Math.Max(1, q.np)) : 0;
					for (int i = 0; i < per; i++)
					{
						tph += tf / R; nph += nfq / R;
						while (nph >= 1) { nph -= 1; uint bit = (lfsr ^ (lfsr >> 3)) & 1; lfsr = (lfsr >> 1) | (bit << 16); }
						int t = q.tone ? ((tph % 1) < 0.5 ? 1 : 0) : 1, nb = q.noise ? (int)(lfsr & 1) : 1;
						mix[fI * per + i] += ((t & nb) - 0.5) * AyLevel[q.vol];
					}
				}
			}
			var pcm = mix.Select(x => (byte)Math.Max(0, Math.Min(255, 128 + x * 80))).ToArray();
			using (var w = new BinaryWriter(File.Create(path)))
			{
				w.Write(System.Text.Encoding.ASCII.GetBytes("RIFF")); w.Write(36 + pcm.Length);
				w.Write(System.Text.Encoding.ASCII.GetBytes("WAVEfmt ")); w.Write(16); w.Write((short)1); w.Write((short)1);
				w.Write(R); w.Write(R); w.Write((short)1); w.Write((short)8);
				w.Write(System.Text.Encoding.ASCII.GetBytes("data")); w.Write(pcm.Length); w.Write(pcm);
			}
		}

		// Оригинал для сравнения на слух (WAV 8 бит с частотой сэмпла)
		public static void PreviewPcm(string path, Pcm p)
		{
			var pcm = p.S.Select(v => (byte)Math.Max(0, Math.Min(255, 128 + v * 127))).ToArray();
			using (var w = new BinaryWriter(File.Create(path)))
			{
				w.Write(System.Text.Encoding.ASCII.GetBytes("RIFF")); w.Write(36 + pcm.Length);
				w.Write(System.Text.Encoding.ASCII.GetBytes("WAVEfmt ")); w.Write(16); w.Write((short)1); w.Write((short)1);
				w.Write(p.Rate); w.Write(p.Rate); w.Write((short)1); w.Write((short)8);
				w.Write(System.Text.Encoding.ASCII.GetBytes("data")); w.Write(pcm.Length); w.Write(pcm);
			}
		}

		// ---------------------------------------------------------------- v3: подбор по точной модели AY
		// Словарь звучаний канала (тон, шум, тон с шумом) отрисован моделью чипа из Unreal (SfxEval.Render) и
		// свёрнут в 24 полосы; кадр получает до трёх голосов жадно в области мощностей: каждый следующий голос
		// (звучание и уровень громкости перебором) — тот, что сильнее всего уменьшает абсолютное логарифмическое
		// расстояние спектра (огибающая учтена им же); шум у голосов общий (один генератор); смена звучания
		// голоса от кадра к кадру — со штрафом (иначе тембр дрожит). Громкость: звук нормируется по своему
		// пику, разница громкостей звуков сжата корнем (тихие тише, но форма не теряется в нижних уровнях).
		public static double Alpha = 0.5, Switch = 0.4, EnvW = 1;
		public static int Voices = 3;
		class Atom { public bool T, N; public int Tp, Np; public double[] P; }
		static readonly Dictionary<int, List<Atom>> atoms = new Dictionary<int, List<Atom>>();
		static readonly double[] lev2 = Enumerable.Range(0, 16).Select(v => Math.Pow(new[] { 0x0000, 0x0340, 0x04C0, 0x06F2, 0x0A44, 0x0F13, 0x1510, 0x227E, 0x289F, 0x414E, 0x5B21, 0x7258, 0x905E, 0xB550, 0xD7A0, 0xFFFF }[v] / 65535.0, 2)).ToArray();

		static List<Atom> Atoms(int rate)
		{
			if (atoms.TryGetValue(rate, out var l)) return l;
			l = new List<Atom>();
			var edges = Edges(rate);
			double L = rate / FrameHz; int w = (int)(2 * L);
			void Add(bool t, bool n, int tp, int np)
			{
				var fr = Enumerable.Repeat((15, t, n, tp, np), 24).ToList();
				var y = SfxEval.Render(new List<List<(int, bool, bool, int, int)>> { fr }, rate);
				var acc = new double[NB]; int k = 0;
				for (int f = 4; f < 20; f++, k++) { var p = Bands(y, (int)(f * L) - w / 2, w, rate, edges); for (int b = 0; b < NB; b++) acc[b] += p[b]; }
				for (int b = 0; b < NB; b++) acc[b] /= k;
				l.Add(new Atom { T = t, N = n, Tp = tp, Np = np, P = acc });
			}
			var tps = new List<int>();
			for (int i = 0; i < 120; i++)
			{
				double fq = 40 * Math.Pow(rate * 0.45 / 40, i / 119.0);
				int tp = Math.Max(1, Math.Min(4095, (int)Math.Round(Clock / (16 * fq))));
				if (!tps.Contains(tp)) tps.Add(tp);
			}
			foreach (int tp in tps) Add(true, false, tp, 0);
			for (int np = 1; np <= 31; np++) Add(false, true, 0, np);
			for (int i = 0; i < tps.Count; i += 4) for (int np = 1; np <= 31; np += 2) Add(true, true, tps[i], np);
			atoms[rate] = l;
			return l;
		}

		static double PeakRms(Pcm p)
		{
			double L = p.Rate / FrameHz, m = 0;
			for (int a = 0; a < p.S.Length; a += (int)L) m = Math.Max(m, Rms(p.S, a, Math.Min(p.S.Length, a + (int)L)));
			return m;
		}

		public static List<List<(int vol, bool tone, bool noise, int tp, int np)>> AnalyseX(Pcm p)
		{
			int V = Voices;
			var vo = new List<List<(int, bool, bool, int, int)>>();
			for (int v = 0; v < V; v++) vo.Add(new List<(int, bool, bool, int, int)>());
			if (p == null || p.S.Length == 0) return vo;
			double pk = PeakRms(p);
			if (pk < 1e-4) return vo;
			double norm = NormRms > 0 ? NormRms : pk;
			// мощность оригинала -> шкала словаря: пик звука — как атом уровня 15, разница звуков сжата (Alpha)
			var A = Atoms(p.Rate);
			var edges = Edges(p.Rate);
			double L = p.Rate / FrameHz; int w = (int)(2 * L);
			double refP = A.Where(a => a.T && !a.N).Average(a => a.P.Sum());         // мощность тона уровня 15
			// амплитуда: пик звука -> RMS 0.5 (тон уровня 15) · (pk/norm)^Alpha; мощность — квадрат
			double gain = 0.5 * Math.Pow(pk / norm, Alpha) / pk, pscale = gain * gain;
			int nf = (int)Math.Ceiling(p.S.Length / L);
			var prev = new int[V]; for (int v = 0; v < V; v++) prev[v] = -1;
			for (int f = 0; f < nf && f < MaxFrames; f++)
			{
				var P = Bands(p.S, (int)((f + 0.5) * L) - w / 2, w, p.Rate, edges);
				for (int b = 0; b < NB; b++) P[b] *= pscale;
				var fr = new (int, bool, bool, int, int)[V];
				double tot = P.Sum();
				if (tot < refP * 1e-6) { for (int c = 0; c < V; c++) vo[c].Add(fr[c]); for (int c = 0; c < V; c++) prev[c] = -1; continue; }   // тишина (-60 дБ)
				double floor = tot * 1e-3 / NB;                 // порог полосы — от энергии кадра (-30 дБ), не от полной шкалы
				var lp = P.Select(x => Math.Log10(x + floor)).ToArray();
				var M = new double[NB];
				double lt = Math.Log10(tot);
				double Cost(double[] m) { double d = 0, ms = 0; for (int b = 0; b < NB; b++) { double e = lp[b] - Math.Log10(m[b] + floor); d += e * e; ms += m[b]; } double et = lt - Math.Log10(ms + 1e-30); return d / NB + EnvW * et * et; }
				double cur = Cost(M);
				int noiseNp = -1;
				var take = new int[V]; for (int v = 0; v < V; v++) take[v] = -1;
				var tlev = new int[V];
				for (int v = 0; v < V; v++)
				{
					int ba = -1, bl = 0; double bc = cur;
					for (int ai = 0; ai < A.Count; ai++)
					{
						var at = A[ai];
						if (at.N && noiseNp >= 0 && at.Np != noiseNp) continue;
						double pen = prev[v] >= 0 && prev[v] != ai ? Switch * 0.01 : 0;
						for (int lv = 1; lv < 16; lv++)
						{
							double d = 0, ms = 0;
							for (int b = 0; b < NB; b++) { double mb = M[b] + at.P[b] * lev2[lv]; double e = lp[b] - Math.Log10(mb + floor); d += e * e; ms += mb; }
							double et = lt - Math.Log10(ms + 1e-30);
							d = d / NB + EnvW * et * et + pen;
							if (d < bc) { bc = d; ba = ai; bl = lv; }
						}
					}
					if (ba < 0 || cur - bc < 0.002) break;
					var a = A[ba];
					for (int b = 0; b < NB; b++) M[b] += a.P[b] * lev2[bl];
					cur = Cost(M);
					if (a.N) noiseNp = a.Np;
					take[v] = ba; tlev[v] = bl;
				}
				// голоса — в каналы: тот же атом, что был в канале, остаётся в нём
				var slot = new int[V]; for (int v = 0; v < V; v++) slot[v] = -1;
				var used = new bool[V];
				for (int v = 0; v < V; v++) if (take[v] >= 0) for (int c = 0; c < V; c++) if (!used[c] && prev[c] == take[v]) { slot[v] = c; used[c] = true; break; }
				for (int v = 0; v < V; v++) if (take[v] >= 0 && slot[v] < 0) for (int c = 0; c < V; c++) if (!used[c]) { slot[v] = c; used[c] = true; break; }
				var np2 = new int[V]; for (int c = 0; c < V; c++) np2[c] = -1;
				for (int v = 0; v < V; v++)
				{
					if (take[v] < 0) continue;
					var a = A[take[v]];
					fr[slot[v]] = (tlev[v], a.T, a.N, a.T ? a.Tp : 0, a.N ? a.Np : 0);
					np2[slot[v]] = take[v];
				}
				prev = np2;
				for (int c = 0; c < V; c++) vo[c].Add(fr[c]);
			}
			foreach (var l in vo) while (l.Count > 0 && l[l.Count - 1].Item1 == 0) l.RemoveAt(l.Count - 1);
			vo = vo.Where(l => l.Count > 0).OrderByDescending(l => l.Count).ToList();
			return vo;
		}

		// Прежний разбор (до 2026-12-10: автокорреляция и переходы через ноль) — только для стенда сравнения (SfxEval)
		public static List<(int vol, bool tone, bool noise, int tp, int np)> AnalyseOld(SoundFx.Pcm p)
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
			SetNorm(sets.Values.SelectMany(l => l));     // общая нормировка громкости — по всем звукам
			var an = new Dictionary<Pcm, List<List<(int vol, bool tone, bool noise, int tp, int np)>>>();
			foreach (var p in sets.Values.SelectMany(l => l)) if (p != null && !an.ContainsKey(p)) an[p] = AnalyseX(p);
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
						int mf = maxFrames;
						var vs = list[i] != null ? an[list[i]].Select(v => v.Take(mf).ToList()).Where(v => v.Count > 0).ToList() : null;
						if (vs == null || vs.Count == 0) continue;
						var bytes = new List<byte> { (byte)vs.Count };       // голосов, затем голоса: u8 кадров, кадры
						foreach (var fr in vs)
						{
							bytes.Add((byte)fr.Count);
							foreach (var q in fr)
							{
								bytes.Add((byte)(q.vol | (q.tone ? 0x10 : 0) | (q.noise ? 0x20 : 0) | (((q.tp >> 8) & 3) << 6)));
								bytes.Add((byte)q.tp);
								bytes.Add((byte)((q.np & 31) | (((q.tp >> 10) & 3) << 5)));
							}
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
