// Данные для генератора наземных миссий (16_battlescape_plan.md §3): наборы MCD, блоки карт
// и тайлсеты по наборам. В отличие от Battle.cs, который замащивал готовое поле сам, здесь
// всё кладётся порознь — карту собирает движок по mapScript, как это делает OpenXcom
// (BattlescapeGenerator::generateMap).
//
// Форматы (u16 — младший байт первым):
//
// MCDSET_<набор> (Blob, a = число частей) — таблица частей набора, по 40 байт:
//   u16 frame   номер первого кадра в тайлсете этого набора (MCD.Frame[0])
//   u8  yofs    P_Level: на сколько пикселей часть опущена при выводе
//   u8  flags   1 нет пола, 2 держит обзор, 4 дверь НЛО, 8 дверь, 16 гравилифт, 32 держит огонь,
//               64 держит дым
//   u8  bigwall тип «большой стены» (0 — нет)
//   u8  type    tile_type (MCD.TileType): 0 пол, 1 западная стена, 2 северная, 3 объект
//   i8  tlevel  T_Level
//   u8  tu      MCD.TU_Walk: цена прохода, 255 — не пройти (по ней же и стены)
//   u8  alt     MCD.Alt_MCD: чем заменяется распахнутая дверь (номер части в этом наборе)
//   u8  fr[7]   MCD.Frame[1..7]: кадры анимации (дверь НЛО открывается кадрами 1..7 по 100 мс,
//               Tile::animate; кадр 7 — открытая)
//   u8  loft[12] MCD.LOFT: номер маски LOFTEMPS на каждые 2 вокселя высоты (снизу)
//   u8  armor, heBlock, dieMcd (часть набора на месте разрушенной, 0 — нет), flammable, footstep,
//       heType, heStrength, smokeBlockage, fuel, lightSource, targetType (MCD.Target_Type),
//       tuFly — MapData оригинала (Mod/MapDataSet.cpp:107-153)
//   за всеми записями — u16 scanG каждой части (MCD.ScanG, MapData::getMiniMapIndex: кадр мини-карты
//   SCANG.DAT — scanG + 35, 0 — не рисуется; MiniMapView.cpp:87-95)
//
// MAPBLK_<блок> (Blob, a = sx, b = sy, c = sz) — блок карты как в оригинале, но снизу вверх:
//   u8 sx, sy, sz, 0; затем sx*sy*sz клеток по 4 байта (пол, западная стена, северная, объект).
//   Байт клетки — сквозной номер части в наборах ТОГО террейна, которому принадлежит блок
//   (0 — пусто), ровно как в MAP оригинала: движок переводит его в номер части миссии,
//   вычитая размеры наборов по порядку (RuleTerrain::getMapData).
//   За клетками — узлы маршрутов ROUTES/<блок>.RMP: u8 n, n x 13 байт { x, y, z (снизу вверх),
//   type, rank, flags, reserved, priority, link[5] } (RouteNodes ниже; узел вне блока — x = #FF).
//
// TILESET_<набор> (Sprset) — кадры набора, 32x40.
//
// ASHEET_<лист>_<процедура>[_T2][_F] (Sprset, UNITS.PAK) — готовые кадры юнита по броне, 32x40:
//   size 1 — 80 кадров (стоя, ходьба, на колене) и кадры падения, size 2 — 288 (или 32 без ходьбы), раскладка и
//   ключ — UnitFrames.cs. Таблица armors ссылается на ресурс полем sheet.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace OxzConv
{
	class BattleData
	{
		public const int TileW = 32, TileH = 40;

		public class Block
		{
			public string Name;
			public int W, L, Sz, Groups;
			public int Revealed;                 // revealedFloors — маска этажей (бит z), открытых сразу
			public int ResId;
		}

		public class Terrain
		{
			public string Name, Script;
			public int Kind;                    // 0 обычный, 1 карта корабля X-COM, 2 карта НЛО
			public int MinDepth, MaxDepth;      // depth: [min, max] (RuleTerrain::_minDepth/_maxDepth), TFTD: 0 — суша
			public List<string> Sets = new List<string>();
			public List<Block> Blocks = new List<Block>();
			public List<string> Civilians = new List<string>();   // civilianTypes (юниты units)
		}

		// Команды mapScript в порядке MapScript.h:45 — движок разбирает их по этим номерам
		public const int C_ADD_BLOCK = 0, C_ADD_LINE = 1, C_ADD_CRAFT = 2, C_ADD_UFO = 3,
			C_DIG_TUNNEL = 4, C_FILL_AREA = 5, C_CHECK_BLOCK = 6, C_REMOVE_BLOCK = 7, C_RESIZE = 8;

		public class Command
		{
			public int Type, Size = 1, Direction, Chances = 100, Executions = 1, Label, Ufo = -1, TunnelLevel = -1;
			public List<int> Rects = new List<int>();      // x, y, w, h в модулях
			public List<int> Groups = new List<int>(), Blocks = new List<int>(), Freqs = new List<int>(),
				MaxUses = new List<int>(), Conditionals = new List<int>(), Replacements = new List<int>();
		}

		public class Script
		{
			public string Name;
			public List<Command> Commands = new List<Command>();
		}

		readonly GameFs gfs;
		readonly OxcomData ox;
		Dictionary<string, List<object>> patches;   // mcdPatches.rul (Battle.LoadPatches)
		readonly string ruleFolder, game;
		readonly ResIds ids;
		readonly List<string> report;

		public readonly List<Terrain> Terrains = new List<Terrain>();
		public readonly List<Script> Scripts = new List<Script>();
		public readonly Dictionary<string, int> SetSize = new Dictionary<string, int>(StringComparer.Ordinal);

		public BattleData(GameFs gfs, OxcomData ox, string ruleFolder, string game, ResIds ids, List<string> report)
		{
			this.gfs = gfs; this.ox = ox; this.ruleFolder = ruleFolder; this.game = game; this.ids = ids; this.report = report;
		}

		// ---------------------------------------------------------------- правила
		// Террейны берутся из terrains.rul, а также из battlescapeTerrainData кораблей и НЛО:
		// у них такая же структура (наборы + блоки), и генератор кладёт их поверх поля.
		public void LoadRules()
		{
			void Add(object o, string nameField, int kind = 0)
			{
				var t = new Terrain { Name = Y.Str(Y.Get(o, nameField)), Script = Y.Str(Y.Get(o, "script")), Kind = kind };
				var dp = Y.List(Y.Get(o, "depth"));
				if (dp != null && dp.Count == 2) { t.MinDepth = Y.Int(dp[0]) & 3; t.MaxDepth = Y.Int(dp[1]) & 3; }
				if (t.Name == null) return;
				foreach (var s in Y.List(Y.Get(o, "mapDataSets")) ?? new List<object>()) t.Sets.Add(Y.Str(s));
				foreach (var b in Y.List(Y.Get(o, "mapBlocks")) ?? new List<object>())
				{
					var blk = new Block
					{
						Name = Y.Str(Y.Get(b, "name")),
						W = Y.Int(Y.Get(b, "width"), 10),
						L = Y.Int(Y.Get(b, "length"), 10),
						Groups = GroupMask(Y.Get(b, "groups")),
						Revealed = Y.Get(b, "revealedFloors") == null ? 0 : GroupMask(Y.Get(b, "revealedFloors")) & 0xFF,
					};
					if (blk.Name != null) t.Blocks.Add(blk);
				}
				var civ = Y.List(Y.Get(o, "civilianTypes"));                 // RuleTerrain.cpp:34, :79
				if (civ != null) foreach (var c in civ) t.Civilians.Add(Y.Str(c));
				else t.Civilians.AddRange(new[] { "MALE_CIVILIAN", "FEMALE_CIVILIAN" });
				if (t.Sets.Count != 0 && t.Blocks.Count != 0) Terrains.Add(t);
			}

			foreach (var o in Y.List(Y.Get(Y.Load(ox.ReadText($"standard/{ruleFolder}/terrains.rul")), "terrains")) ?? new List<object>())
				Add(o, "name");
			// корабли и НЛО: их карта лежит в battlescapeTerrainData, имя террейна — имя карты
			foreach (var file in new[] { "crafts.rul", "ufos.rul" })
			{
				var list = Y.List(Y.Get(Y.Load(ox.ReadText($"standard/{ruleFolder}/{file}")), file == "crafts.rul" ? "crafts" : "ufos"));
				foreach (var o in list ?? new List<object>())
				{
					var d = Y.Get(o, "battlescapeTerrainData");
					if (d != null) Add(d, "name", file == "crafts.rul" ? 1 : 2);
				}
			}
		}

		// Боевые поля развёртываний (alienDeployments.rul): размер карты, скрипт и террейны.
		// Порядок записей тот же, что у таблицы правил alienDeployments, — движок берёт их по
		// её номеру (в геоскейпе развёртывание хранится у места миссии, state.h: site_t).
		public class Deploy
		{
			public int W = 5, L = 5, H = 4, Script = -1, MinDepth, MaxDepth;
			public List<int> Terrains = new List<int>();
		}

		public readonly List<Deploy> Deploys = new List<Deploy>();

		public void LoadDeployments()
		{
			foreach (var o in Y.List(Y.Get(Y.Load(ox.ReadText($"standard/{RuleFolderName}/alienDeployments.rul")), "alienDeployments")) ?? new List<object>())
			{
				var d = new Deploy
				{
					W = Y.Int(Y.Get(o, "width"), 50) / 10,
					L = Y.Int(Y.Get(o, "length"), 50) / 10,
					H = Y.Int(Y.Get(o, "height"), 4),
					Script = ScriptIndex(Y.Str(Y.Get(o, "script"))),
				};
				var dp = Y.List(Y.Get(o, "depth"));                    // AlienDeployment::_minDepth/_maxDepth
				if (dp != null && dp.Count == 2) { d.MinDepth = Y.Int(dp[0]) & 15; d.MaxDepth = Y.Int(dp[1]) & 15; }
				foreach (var t in Y.List(Y.Get(o, "terrains")) ?? new List<object>())
				{
					int i = TerrainIndex(Y.Str(t));
					if (i >= 0 && d.Terrains.Count < 4) d.Terrains.Add(i);
				}
				Deploys.Add(d);
			}
		}

		string RuleFolderName => ruleFolder;

		// DEPLOYS (Blob, a = число записей), по 12 байт:
		//   u8 модулей по X, u8 по Y, u8 этажей, i16 скрипт (-1 — из террейна),
		//   u8 сколько террейнов, u8 terr[4] — их номера, u8 глубина (minDepth | maxDepth << 4), u8 флаги (пока 0). До 2026-11-14
		//   запись была 11 байт при чтении по 12 — у всех развёртываний, кроме первого, — чужие поля
		byte[] EncodeDeploys()
		{
			var b = new List<byte> { (byte)Deploys.Count, (byte)(Deploys.Count >> 8) };
			foreach (var d in Deploys)
			{
				b.Add((byte)d.W); b.Add((byte)d.L); b.Add((byte)d.H);
				b.Add((byte)(d.Script < 0 ? 0xFF : d.Script)); b.Add((byte)(d.Script < 0 ? 0xFF : d.Script >> 8));
				b.Add((byte)d.Terrains.Count);
				for (int i = 0; i < 4; i++) b.Add((byte)(i < d.Terrains.Count ? d.Terrains[i] : 0));
				b.Add((byte)(d.MinDepth | d.MaxDepth << 4));
				b.Add(0);
			}
			return b.ToArray();
		}

		// mapScripts.rul: список скриптов, у каждого — список команд (MapScript::load)
		public void LoadScripts()
		{
			var cmdName = new Dictionary<string, int>(StringComparer.Ordinal)
			{
				{ "addBlock", C_ADD_BLOCK }, { "addLine", C_ADD_LINE }, { "addCraft", C_ADD_CRAFT },
				{ "addUFO", C_ADD_UFO }, { "digTunnel", C_DIG_TUNNEL }, { "fillArea", C_FILL_AREA },
				{ "checkBlock", C_CHECK_BLOCK }, { "removeBlock", C_REMOVE_BLOCK }, { "resize", C_RESIZE },
			};
			var dirName = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase)
			{ { "vertical", 1 }, { "horizontal", 2 }, { "both", 3 } };
			// тип замены в тоннеле: 0 пол, 1 западная стена, 2 северная стена, 3 объект, 4 угол
			// (drillModules: «corner» — стена у соседа на краю тоннеля, если её там нет; mapgen.c tun_drill)
			var replName = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase)
			{ { "floor", 0 }, { "westWall", 1 }, { "northWall", 2 }, { "object", 3 }, { "corner", 4 } };

			foreach (var o in Y.List(Y.Get(Y.Load(ox.ReadText($"standard/{ruleFolder}/mapScripts.rul")), "mapScripts")) ?? new List<object>())
			{
				var sc = new Script { Name = Y.Str(Y.Get(o, "type")) };
				if (sc.Name == null) continue;
				foreach (var c in Y.List(Y.Get(o, "commands")) ?? new List<object>())
				{
					string ct = Y.Str(Y.Get(c, "type"));
					if (ct == null || !cmdName.ContainsKey(ct)) { report.Add($"  battle: script {sc.Name}: unknown command {ct}"); continue; }
					var cm = new Command { Type = cmdName[ct] };
					// size: число или пара [x, y] (MapScript::load: _sizeX, _sizeY) — у пары x | y << 8 (y = 0 — как x)
					var szl = Y.List(Y.Get(c, "size"));
					cm.Size = szl != null && szl.Count == 2 ? (Y.Int(szl[0], 1) | Y.Int(szl[1], 1) << 8) : Y.Int(Y.Get(c, "size"), 1);
					string dir = Y.Str(Y.Get(c, "direction"));
					if (dir != null && dirName.ContainsKey(dir)) cm.Direction = dirName[dir];
					cm.Chances = Y.Int(Y.Get(c, "executionChances"), 100);
					cm.Executions = Y.Int(Y.Get(c, "executions"), 1);
					cm.Label = Y.Int(Y.Get(c, "label"), 0);
					foreach (var r in Y.List(Y.Get(c, "rects")) ?? new List<object>())
					{
						var v = Y.List(r);
						for (int i = 0; i < 4; i++) cm.Rects.Add(v != null && i < v.Count ? Y.Int(v[i]) : 0);
					}
					void Nums(string field, List<int> to)
					{
						var v = Y.Get(c, field);
						if (v == null) return;
						var l = Y.List(v);
						if (l != null) foreach (var x in l) to.Add(Y.Int(x));
						else to.Add(Y.Int(v));
					}
					Nums("groups", cm.Groups); Nums("blocks", cm.Blocks); Nums("freqs", cm.Freqs);
					Nums("maxUses", cm.MaxUses); Nums("conditionals", cm.Conditionals);
					var td = Y.Get(c, "tunnelData");
					if (td != null)
					{
						cm.TunnelLevel = Y.Int(Y.Get(td, "level"), 0);
						foreach (var r in Y.List(Y.Get(td, "MCDReplacements")) ?? new List<object>())
						{
							string rt = Y.Str(Y.Get(r, "type"));
							cm.Replacements.Add(rt != null && replName.ContainsKey(rt) ? replName[rt] : 3);
							cm.Replacements.Add(Y.Int(Y.Get(r, "set"), -1));
							cm.Replacements.Add(Y.Int(Y.Get(r, "entry"), -1));
						}
					}
					// UFOName ссылается на террейн из ufos.rul — номер разрешаем при записи
					cm.Ufo = TerrainIndex(Y.Str(Y.Get(c, "UFOName")));
					sc.Commands.Add(cm);
				}
				Scripts.Add(sc);
			}
		}

		public int TerrainIndex(string name)
		{
			if (name == null) return -1;
			for (int i = 0; i < Terrains.Count; i++) if (Terrains[i].Name == name) return i;
			return -1;
		}

		public int ScriptIndex(string name)
		{
			if (name == null) return -1;
			for (int i = 0; i < Scripts.Count; i++) if (Scripts[i].Name == name) return i;
			return -1;
		}

		// groups: число или список чисел. Группы OpenXcom: 0 обычный, 1 посадочная площадка,
		// 2 перекрёсток дорог, 3 дорога V, 4 дорога H, 5 НЛО, 6 корабль (MapBlockType).
		static int GroupMask(object v)
		{
			if (v == null) return 1;                       // по умолчанию группа 0
			int m = 0;
			var l = Y.List(v);
			if (l != null) foreach (var x in l) m |= 1 << (Y.Int(x) & 15);
			else m |= 1 << (Y.Int(v) & 15);
			return m;
		}

		// ---------------------------------------------------------------- таблицы для движка
		// TERRAINS (Blob, a = число террейнов): u16 n, n x u16 смещение записи; запись:
		//   i16 script (-1 нет), u8 nSets, u8 nBlocks, u8 kind (биты 0-1: 0 террейн, 1 корабль, 2 НЛО;
		//   биты 2-3 — minDepth, 4-5 — maxDepth террейна),
		//   nSets x { u16 MCDSET, u16 TILESET },
		//   nBlocks x { u16 ресурс MAPBLK, u8 w, u8 l, u8 sz, u16 groups, u8 revealed } — размеры в клетках,
		//   revealed — маска этажей revealedFloors (MapBlock::isFloorRevealed, открыты сразу),
		//   groups — маска групп блока (бит 0 — обычный, 1 — посадочная площадка, …; до 15 —
		//   у TFTD ENTRY05–08 группы 7..10, байтом они терялись).
		byte[] EncodeTerrains()
		{
			var head = new List<byte>();
			var body = new List<byte>();
			void U16(List<byte> to, int v) { to.Add((byte)v); to.Add((byte)(v >> 8)); }
			U16(head, Terrains.Count);
			int tableEnd = 2 + Terrains.Count * 2;
			foreach (var t in Terrains)
			{
				U16(head, tableEnd + body.Count);
				U16(body, t.Script == null ? 0xFFFF : (ScriptIndex(t.Script) < 0 ? 0xFFFF : ScriptIndex(t.Script)));
				body.Add((byte)t.Sets.Count); body.Add((byte)t.Blocks.Count); body.Add((byte)(t.Kind | t.MinDepth << 2 | t.MaxDepth << 4));
				foreach (var s in t.Sets) { U16(body, ids.Id($"MCDSET_{s}")); U16(body, ids.Id($"TILESET_{s}")); }
				foreach (var b in t.Blocks)
				{
					U16(body, ids.Id($"MAPBLK_{b.Name}"));
					body.Add((byte)b.W); body.Add((byte)b.L); body.Add((byte)b.Sz); U16(body, b.Groups);
					body.Add((byte)b.Revealed);
				}
			}
			return head.Concat(body).ToArray();
		}

		// MAPSCRIPTS (Blob, a = число скриптов): u16 n, n x u16 смещение; скрипт: u16 команд,
		// затем команды. Команда (все поля i16, длина в словах — первым):
		//   len, type, size, direction, chances, executions, label, ufo (номер террейна), tunnelLevel,
		//   nRects, nGroups, nBlocks, nFreqs, nMaxUses, nCond, nRepl, затем сами списки в этом порядке.
		byte[] EncodeScripts()
		{
			var head = new List<byte>();
			var body = new List<byte>();
			void U16(List<byte> to, int v) { to.Add((byte)v); to.Add((byte)(v >> 8)); }
			U16(head, Scripts.Count);
			int tableEnd = 2 + Scripts.Count * 2;
			foreach (var sc in Scripts)
			{
				U16(head, tableEnd + body.Count);
				U16(body, sc.Commands.Count);
				foreach (var c in sc.Commands)
				{
					var w = new List<int> { 0, c.Type, c.Size, c.Direction, c.Chances, c.Executions, c.Label, c.Ufo, c.TunnelLevel,
						c.Rects.Count / 4, c.Groups.Count, c.Blocks.Count, c.Freqs.Count, c.MaxUses.Count, c.Conditionals.Count, c.Replacements.Count / 3 };
					w.AddRange(c.Rects); w.AddRange(c.Groups); w.AddRange(c.Blocks);
					w.AddRange(c.Freqs); w.AddRange(c.MaxUses); w.AddRange(c.Conditionals); w.AddRange(c.Replacements);
					w[0] = w.Count;
					foreach (var v in w) U16(body, v & 0xFFFF);
				}
			}
			return head.Concat(body).ToArray();
		}

		// ---------------------------------------------------------------- кадры брони
		// ASHEET_<лист>_<процедура>[_T2][_F] (Sprset, кадры 32x40) — готовые кадры юнита, собранные
		// как UnitSprite::draw (раскладка и ключ — UnitFrames.cs). Броня ссылается на свой
		// ресурс полем sheet таблицы armors (RulesSchema.cs): ArmorSheets — тип брони -> имя.
		public readonly Dictionary<string, string> ArmorSheets = new Dictionary<string, string>(StringComparer.Ordinal);
		public readonly Dictionary<string, string> TurretSheets = new Dictionary<string, string>(StringComparer.Ordinal);   // предмет техники -> лист с башней

		// Лист частей UNIT_<лист> (поле parts таблицы armors): юниты, держащие предмет в руках, движок
		// собирает по частям, как UnitSprite (src/battlescape/bsprite.c) — руки с оружием, кадр HANDOB,
		// поза прицеливания. Это процедуры с sortRifles: drawRoutine0 (0, 10, 13, 14, 15), 1 и 6
		// (REF/OpenXcom/src/Battlescape/UnitSprite.cpp:209, 597, 1024); процедура 4 держит предмет
		// поверх собранного кадра ASHEET. Лист такого юнита кладётся целиком, с номерами кадров
		// оригинала. Бойцы X-COM (XCOM_*, TDXCOM_*) — своим листом (bload.c), им поле не нужно.
		public readonly Dictionary<string, string> ArmorParts = new Dictionary<string, string>(StringComparer.Ordinal);
		public static bool PartRoutine(int r) => r == 0 || r == 1 || r == 6 || r == 10 || r == 13 || r == 14 || r == 15;

		HashSet<string> CollectPartSheets()
		{
			var set = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (var o in Y.List(Y.Get(Y.Load(ox.ReadText($"standard/{ruleFolder}/armors.rul")), "armors")) ?? new List<object>())
			{
				string type = Y.Str(Y.Get(o, "type")), sheet = Y.Str(Y.Get(o, "spriteSheet"));
				if (type == null || sheet == null) continue;
				if (sheet.EndsWith(".PCK", StringComparison.OrdinalIgnoreCase)) sheet = sheet.Substring(0, sheet.Length - 4);
				if (Y.Int(Y.Get(o, "size"), 1) > 1 || !PartRoutine(Y.Int(Y.Get(o, "drawingRoutine"), 0))) continue;
				if (sheet.StartsWith("XCOM_", StringComparison.OrdinalIgnoreCase) || sheet.StartsWith("TDXCOM_", StringComparison.OrdinalIgnoreCase)) continue;
				if (!gfs.Has($"UNITS/{sheet}.PCK") || !gfs.Has($"UNITS/{sheet}.TAB")) continue;
				set.Add(sheet);
				ArmorParts[type] = $"UNIT_{sheet.ToUpperInvariant()}";
			}
			return set;
		}

		int BuildArmorSheets(PakWriter unitPak, string prevDir, byte[] pal)
		{
			bool tftd = game == "TFTD";
			var done = new HashSet<string>(StringComparer.Ordinal);
			var sheetCache = new Dictionary<string, List<Img>>(StringComparer.Ordinal);
			var info = new List<string>();
			UnitFrames.Lost = UnitFrames.Clipped = UnitFrames.Missing = 0;
			long lostMax = 0;
			string lostMaxName = null;
			int n = 0;
			var byType = new Dictionary<string, UnitFrames.Armor>(StringComparer.Ordinal);
			// лист одной брони (и башни): готовые кадры в UNITS.PAK; вернёт имя ресурса, null — листа нет
			string Build(UnitFrames.Armor a)
			{
				string name = UnitFrames.ResName(a, tftd);
				if (done.Contains(name)) return name;
				if (!sheetCache.TryGetValue(a.Sheet, out var src))
				{
					if (!gfs.Has($"UNITS/{a.Sheet}.PCK") || !gfs.Has($"UNITS/{a.Sheet}.TAB")) { report.Add($"  battle: armor {a.Type}: no UNITS/{a.Sheet}.PCK"); return null; }
					src = Formats.DecodePck(gfs.Read($"UNITS/{a.Sheet}.PCK"), gfs.Read($"UNITS/{a.Sheet}.TAB"), TileW, TileH);
					sheetCache[a.Sheet] = src;
				}
				long lost0 = UnitFrames.Lost, clip0 = UnitFrames.Clipped, miss0 = UnitFrames.Missing;
				UnitFrames.Missing = 0;
				var frames = UnitFrames.Build(src, a, tftd);   // с башней — 32 «стоя» и 8 кадров башни (ходьбы 2x2 движок не рисует)
				byte[] sprset;
				bool walk = true;
				try { sprset = Sprites.EncodeSprset(frames, true); }
				catch (InvalidDataException)
				{
					// Ходьба 2x2 не влезла в SPRSET (смещение кадра — u16 в словах, данные до 128 КБ):
					// остаются 32 кадра «стоя», движок поймёт по числу кадров, что ходьбы нет.
					walk = false;
					UnitFrames.Lost = lost0; UnitFrames.Clipped = clip0; UnitFrames.Missing = 0;
					frames = UnitFrames.Build(src, a, tftd, false);
					sprset = Sprites.EncodeSprset(frames, true);
				}
				if (UnitFrames.Missing != 0) report.Add($"  battle: {name}: {UnitFrames.Missing} missing frame refs (sheet has {src.Count})");
				UnitFrames.Missing += miss0;
				long lost = UnitFrames.Lost - lost0;
				if (lost > lostMax) { lostMax = lost; lostMaxName = name; }
				unitPak.Add(ids.Id(name), ResType.Sprset, sprset, frames.Count, TileW, TileH);
				done.Add(name);
				n++;
				info.Add($"{name.Substring(7)} {frames.Count}{(walk ? "" : " (no walk)")} {(sprset.Length + 512) / 1024}K");
				if (prevDir != null) PreviewArmorSheet(prevDir, name, frames, a.Size, pal);
				return name;
			}
			// armors.rul: spriteSheet, drawingRoutine (0), size (1), movementType (0), forcedTorso (0) — Armor::load
			foreach (var o in Y.List(Y.Get(Y.Load(ox.ReadText($"standard/{ruleFolder}/armors.rul")), "armors")) ?? new List<object>())
			{
				var a = new UnitFrames.Armor
				{
					Type = Y.Str(Y.Get(o, "type")),
					Sheet = Y.Str(Y.Get(o, "spriteSheet")),
					Routine = Y.Int(Y.Get(o, "drawingRoutine"), 0),
					Size = Y.Int(Y.Get(o, "size"), 1),
					Movement = Y.Int(Y.Get(o, "movementType"), 0),
					ForcedTorso = Y.Int(Y.Get(o, "forcedTorso"), 0),
					DeathFrames = Y.Int(Y.Get(o, "deathFrames"), 3),
				};
				if (a.Type == null || a.Sheet == null) continue;
				if (a.Sheet.EndsWith(".PCK", StringComparison.OrdinalIgnoreCase)) a.Sheet = a.Sheet.Substring(0, a.Sheet.Length - 4);
				var nm = Build(a);
				if (nm != null) { ArmorSheets[a.Type] = nm; byType[a.Type] = a; }
			}
			// Техника с башней (turretType предмета: UnitSprite drawRoutine2 / 11): лист брони её юнита (units — тот же id, что у
			// предмета) с башней в кадрах — на каждый тип башни свой, имя — в TurretSheets (items.turretSheet)
			var units = new Dictionary<string, string>(StringComparer.Ordinal);
			foreach (var o in Y.List(Y.Get(Y.Load(ox.ReadText($"standard/{ruleFolder}/units.rul")), "units")) ?? new List<object>())
			{
				string ut = Y.Str(Y.Get(o, "type")), ua = Y.Str(Y.Get(o, "armor"));
				if (ut != null && ua != null) units[ut] = ua;
			}
			foreach (var o in Y.List(Y.Get(Y.Load(ox.ReadText($"standard/{ruleFolder}/items.rul")), "items")) ?? new List<object>())
			{
				string it = Y.Str(Y.Get(o, "type"));
				int tt = Y.Int(Y.Get(o, "turretType"), -1);
				if (it == null || tt < 0 || !units.TryGetValue(it, out var ua) || !byType.TryGetValue(ua, out var ba)) continue;
				if (ba.Routine != 2 && ba.Routine != 11) continue;
				var ta = new UnitFrames.Armor { Type = ba.Type, Sheet = ba.Sheet, Routine = ba.Routine, Size = ba.Size, Movement = ba.Movement,
					ForcedTorso = ba.ForcedTorso, DeathFrames = ba.DeathFrames, Turret = tt };
				var nm = Build(ta);
				if (nm != null) TurretSheets[it] = nm;
			}
			report.Add($"armor sheets: {string.Join(", ", info)}");
			report.Add($"armor sheets: {UnitFrames.Lost} px outside 32x40 (max {lostMax} in {lostMaxName}), {UnitFrames.Clipped} px off canvas (as in OpenXcom)");
			return n;
		}

		// Лист для глаз: size 1 — строки по 8 кадров (стоя, 8 строк ходьбы, на колене);
		// size 2 — части собраны в ромб 2x2 (стоя, затем ходьба по направлениям).
		static void PreviewArmorSheet(string prevDir, string name, List<Img> frames, int size, byte[] pal)
		{
			var cells = new List<Img>();
			if (size <= 1) cells = frames;
			else for (int i = 0; i + 3 < frames.Count; i += 4) cells.Add(UnitFrames.Compose2x2(frames, i));
			var sheet = Sprites.Sheet(cells, 8);
			var big = new Img(sheet.W * 2, sheet.H * 2);        // вдвое крупнее — чтобы разглядеть
			for (int y = 0; y < big.H; y++)
				for (int x = 0; x < big.W; x++) big.Px[y * big.W + x] = sheet.Px[(y >> 1) * sheet.W + (x >> 1)];
			File.WriteAllBytes(Path.Combine(prevDir, name + ".png"), Png.EncodeIndexed(big, Cram.Pal6To8(pal)));
		}

		// ---------------------------------------------------------------- узлы маршрутов
		// ROUTES/<блок>.RMP (BattlescapeGenerator::loadRMP, BattlescapeGenerator.cpp:1694): записи
		// по 24 байта — [0] y, [1] x, [2] z (сверху вниз), [4 + j*3] связь j = 0..4, [19] type,
		// [20] rank, [21] flags, [22] reserved, [23] priority. В хвост MAPBLK кладётся u8 n и n
		// записей по 13 байт: x, y, z (снизу вверх: sz-1-z), type, rank, flags, reserved,
		// priority, link[5]. Связь — как в файле: 0..250 — номер узла этого блока, 251..255 —
		// особые (255 нет, 254 север, 253 восток, 252 юг, 251 запад; loadRMP: connectID - 256).
		// Узел вне блока OpenXcom заменяет пустышкой (setDummy), чтобы номера связей не съехали,
		// а связи на него обрывает (= -1): здесь он остаётся с x = #FF, обрыв — забота движка.
		int nodesMax, nodesTotal, nodesOut, linksToOut;
		string nodesMaxBlock;

		byte[] RouteNodes(string block, Battle.MapBlock m)
		{
			if (!gfs.Has($"ROUTES/{block}.RMP")) { report.Add($"  battle: no ROUTES/{block}.RMP"); return new byte[] { 0 }; }
			var f = gfs.Read($"ROUTES/{block}.RMP");
			int n = f.Length / 24;
			if (n > 255) { report.Add($"  battle: ROUTES/{block}.RMP: {n} nodes > 255, cut"); n = 255; }
			var o = new byte[1 + n * 13];
			o[0] = (byte)n;
			var outside = new bool[n];
			for (int i = 0; i < n; i++)
			{
				int s = i * 24, d = 1 + i * 13;
				int y = f[s], x = f[s + 1], z = f[s + 2];
				bool inside = x < m.Sx && y < m.Sy && z < m.Sz;
				outside[i] = !inside;
				o[d] = (byte)(inside ? x : 0xFF); o[d + 1] = (byte)y; o[d + 2] = (byte)(inside ? m.Sz - 1 - z : z);
				for (int k = 0; k < 5; k++) o[d + 3 + k] = f[s + 19 + k];
				for (int j = 0; j < 5; j++) o[d + 8 + j] = f[s + 4 + j * 3];
			}
			if (n > nodesMax) { nodesMax = n; nodesMaxBlock = block; }
			nodesTotal += n;
			for (int i = 0; i < n; i++)
			{
				if (outside[i]) { nodesOut++; continue; }
				for (int j = 0; j < 5; j++) { int l = o[1 + i * 13 + 8 + j]; if (l <= 250 && (l >= n || outside[l])) linksToOut++; }
			}
			return o;
		}

		// ---------------------------------------------------------------- данные
		public (int sets, int blocks, long mcdBytes, long mapBytes, long tileBytes) Build(string outDir, string prevDir, byte[] pal)
		{
			var mcdPak = new PakWriter(game);
			var mapPak = new PakWriter(game);
			var tilePak = new PakWriter(game);
			var doneSets = new HashSet<string>(StringComparer.Ordinal);
			var doneBlocks = new HashSet<string>(StringComparer.Ordinal);
			int nSets = 0, nBlocks = 0;
			long mcdBytes = 0, tileBytes = 0, mapBytes = 0;

			foreach (var t in Terrains)
			{
				foreach (var s in t.Sets)
				{
					if (!doneSets.Add(s)) continue;
					if (!gfs.Has($"TERRAIN/{s}.MCD")) { report.Add($"  battle: no TERRAIN/{s}.MCD"); continue; }
					var parts = Battle.ReadMcd(gfs.Read($"TERRAIN/{s}.MCD"));
					Battle.ApplyPatch(patches ?? (patches = Battle.LoadPatches(ox, ruleFolder)), s, parts);
					SetSize[s] = parts.Count;
					var data = new byte[parts.Count * 42];   // за записями — ScanG частей (u16), мини-карта
					for (int i = 0; i < parts.Count; i++)
					{
						var r = parts[i];
						int o = i * 40;
						data[o] = r.Frame[0]; data[o + 1] = 0;          // кадры набора идут подряд
						data[o + 2] = (byte)r.PLevel;
						data[o + 3] = (byte)((r.NoFloor ? 1 : 0) | (r.StopLOS ? 2 : 0) | (r.UfoDoor ? 4 : 0) | (r.Door ? 8 : 0) | (r.GravLift ? 16 : 0)
							| (r.BlockFire ? 32 : 0) | (r.BlockSmoke ? 64 : 0));
						data[o + 4] = (byte)r.BigWall;
						data[o + 5] = (byte)r.TileType;
						data[o + 6] = (byte)r.TLevel;
						data[o + 7] = (byte)r.TuWalk;
						data[o + 8] = (byte)r.Alt;
						Array.Copy(r.Frame, 1, data, o + 9, 7);
						Array.Copy(r.Loft, 0, data, o + 16, 12);
						data[o + 28] = (byte)r.Armor; data[o + 29] = (byte)r.HeBlock; data[o + 30] = (byte)r.DieMcd;
						data[o + 31] = (byte)r.Flammable; data[o + 32] = (byte)r.Footstep; data[o + 33] = (byte)r.HeType;
						data[o + 34] = (byte)r.HeStrength; data[o + 35] = (byte)r.SmokeBlock; data[o + 36] = (byte)r.Fuel;
						data[o + 37] = (byte)r.Light; data[o + 38] = (byte)r.Special; data[o + 39] = (byte)r.TuFly;
						data[parts.Count * 40 + i * 2] = (byte)r.ScanG; data[parts.Count * 40 + i * 2 + 1] = (byte)(r.ScanG >> 8);
					}
					mcdPak.Add(ids.Id($"MCDSET_{s}"), ResType.Blob, data, parts.Count);
					mcdBytes += data.Length;
					nSets++;

					if (!gfs.Has($"TERRAIN/{s}.PCK") || !gfs.Has($"TERRAIN/{s}.TAB")) continue;
					var frames = Formats.DecodePck(gfs.Read($"TERRAIN/{s}.PCK"), gfs.Read($"TERRAIN/{s}.TAB"), TileW, TileH);
					var sprset = Sprites.EncodeSprset(frames);
					tilePak.Add(ids.Id($"TILESET_{s}"), ResType.Sprset, sprset, frames.Count, TileW, TileH);
					tileBytes += sprset.Length;
				}

				foreach (var b in t.Blocks)
				{
					if (!doneBlocks.Add(b.Name)) continue;
					if (!gfs.Has($"MAPS/{b.Name}.MAP")) { report.Add($"  battle: no MAPS/{b.Name}.MAP"); continue; }
					var m = Battle.ReadMap(gfs.Read($"MAPS/{b.Name}.MAP"));
					b.Sz = m.Sz;
					var nodes = RouteNodes(b.Name, m);
					var data = new byte[4 + m.Cells.Length + nodes.Length];
					data[0] = (byte)m.Sx; data[1] = (byte)m.Sy; data[2] = (byte)m.Sz;
					Array.Copy(m.Cells, 0, data, 4, m.Cells.Length);
					Array.Copy(nodes, 0, data, 4 + m.Cells.Length, nodes.Length);
					mapPak.Add(ids.Id($"MAPBLK_{b.Name}"), ResType.Blob, data, m.Sx, m.Sy, m.Sz);
					mapBytes += data.Length;
					nBlocks++;
				}
			}
			// размеры блоков из правил могли разойтись с файлом — движку нужны настоящие
			foreach (var t in Terrains)
				foreach (var b in t.Blocks)
					if (b.Sz == 0 && gfs.Has($"MAPS/{b.Name}.MAP"))
						b.Sz = gfs.Read($"MAPS/{b.Name}.MAP")[2];

			// Спрайты юнитов (UNITS/*.PCK): кадры 32x40, из них UnitSprite собирает бойца —
			// ноги, торс и руки по направлению (16 §…, UnitSprite::drawRoutine0). Кладём целиком,
			// миссия грузит только нужные листы.
			var unitPak = new PakWriter(game);
			int nUnits = 0;
			long unitBytes = 0;
			var partSheets = CollectPartSheets();
			var partInfo = new List<string>();
			foreach (var file in gfs.List("UNITS", "PCK"))
			{
				string name = file.Substring(0, file.Length - 4);
				if (name == "BIGOBS" || name == "FLOOROB" || name == "HANDOB") continue;   // они в ITEMS.PAK
				if (!gfs.Has($"UNITS/{name}.TAB")) continue;
				var all = Formats.DecodePck(gfs.Read($"UNITS/{name}.PCK"), gfs.Read($"UNITS/{name}.TAB"), TileW, TileH);
				if (all.Count == 0) continue;
				// Лист целиком (до 300 кадров) в SPRSET не влезает, да и не нужен: берём позы
				// «стоя» и «на колене» по восьми направлениям (UnitSprite::drawRoutine0:
				// larm 0, rarm 8, legsStand 16, legsKneel 24, торс 32 у UFO и 270 у наземных
				// юнитов TFTD) и ходьбу. Порядок кадров в листе — 232 штуки:
				//   0-7 левая рука, 8-15 правая, 16-23 ноги стоя, 24-31 торс, 32-39 ноги на колене,
				//   40-231 ходьба, 232-263 руки с оружием — кадры оригинала с теми же номерами: для направления d левая рука
				//   40+24d, правая 48+24d, ноги 56+24d, по восемь фаз (larmWalk, rarmWalk, legsWalk).
				// Остальные позы (стрельба, полёт) — когда дойдёт до них.
				int torso = game == "TFTD" && all.Count > 277 ? 270 : 32;
				var idx = new List<int>();
				for (int i = 0; i < 24; i++) idx.Add(i);
				for (int i = 0; i < 8; i++) idx.Add(torso + i);
				for (int i = 24; i < 32; i++) idx.Add(i);            // ноги на колене
				// ходьба — пока у бойцов X-COM (правила 0 и 13): у пришельцев раскладка листа своя
				// (drawRoutine 1..), и 232 кадра крупных пришельцев не влезают в SPRSET (128 КБ)
				// 232-263 — руки с оружием, кадры оригинала с теми же номерами: у UFO rarm1H 232,
				// larm2H 240, rarm2H 248, rarmShoot 256; у TFTD (правило 13) larm2H 232,
				// rarm2H = rarmShoot 240, rarm1H 248 (UnitSprite::drawRoutine0)
				// 264-266 — падение (STATUS_COLLAPSING, die + getFallingPhase, deathFrames 3): у UFO
				// кадры 264.., у TFTD — 256.. наземного акванавта (торс 270) или 259.. подводного
				// (торс 32) — UnitSprite.cpp:223, 236, 254, 303-308
				if (name.StartsWith("XCOM_") || name.StartsWith("TDXCOM_"))
				{
					for (int i = 40; i < 264; i++) idx.Add(i);
					int die = game != "TFTD" ? 264 : torso == 270 ? 256 : 259;
					for (int i = 0; i < 3; i++) idx.Add(die + i);
					// 267-277 у TFTD — подводный боец в шлеме (бой с глубиной > 0, UnitSprite::_helmet):
					// торс 32..39 и падение 259..261; движок подставляет их вместо 24..31 и 264..266 (bload.c)
					if (torso == 270) { for (int i = 32; i < 40; i++) idx.Add(i); for (int i = 259; i < 262; i++) idx.Add(i); }
					// женский торс без шлема (UnitSprite.cpp:221-274, femaleTorso): у UFO — 267..274 (кадры
					// оригинала, те же номера), у TFTD — 278..285 из 262..269; в шлеме — тот же, что у мужчины
					int fem = game != "TFTD" ? 267 : torso == 270 ? 262 : -1;
					if (fem >= 0) for (int i = 0; i < 8; i++) idx.Add(fem + i);
				}
				var frames = new List<Img>();
				foreach (var i in idx) frames.Add(i < all.Count ? all[i] : all[0]);
				// лист частей пришельца (ArmorParts): все кадры, номера — как в оригинале
				if (partSheets.Contains(name)) { frames = all; partInfo.Add($"{name} {all.Count}"); }
				var sprset = Sprites.EncodeSprset(frames);
				unitPak.Add(ids.Id($"UNIT_{name}"), ResType.Sprset, sprset, frames.Count, TileW, TileH);
				unitBytes += sprset.Length;
				nUnits++;
			}
			var sheets = BuildArmorSheets(unitPak, prevDir, pal);
			var ru = unitPak.Write(Path.Combine(outDir, "UNITS.PAK"));
			report.Add($"UNITS.PAK: {nUnits} sheets + {sheets} armor sheets, {(ru.bytes + 512) / 1024} KB");
			report.Add($"unit part sheets (aliens with items): {string.Join(", ", partInfo)}");

			mcdPak.Add(ids.Id("TERRAINS"), ResType.Blob, EncodeTerrains(), Terrains.Count);
			mcdPak.Add(ids.Id("MAPSCRIPTS"), ResType.Blob, EncodeScripts(), Scripts.Count);
			mcdPak.Add(ids.Id("DEPLOYS"), ResType.Blob, EncodeDeploys(), Deploys.Count);
			// LOFTEMPS.DAT — маски вокселей 16x16 (по 16 слов, бит 15 - x): у UFO в GEODATA, у TFTD в TERRAIN
			// (TileEngine::voxelCheck); a — число масок
			string lt = gfs.Has("GEODATA/LOFTEMPS.DAT") ? "GEODATA/LOFTEMPS.DAT" : gfs.Has("TERRAIN/LOFTEMPS.DAT") ? "TERRAIN/LOFTEMPS.DAT" : null;
			if (lt != null) { var lb = gfs.Read(lt); mcdPak.Add(ids.Id("LOFTEMPS"), ResType.Blob, lb, lb.Length / 32); }
			// SCANG.DAT — кадры мини-карты 4x4 подряд по 16 байт, как в файле (a — число кадров): мини-карта боя
			// (bmmap.c) и значок взведённой гранаты (scr_inv2.c); в бою GEO.PAK недоступен
			{ var sg = gfs.Read("GEODATA/SCANG.DAT"); mcdPak.Add(ids.Id("SCANG.DAT"), ResType.Blob, sg, sg.Length / 16); }
			var rm = mcdPak.Write(Path.Combine(outDir, "MCD.PAK"));
			var rb = mapPak.Write(Path.Combine(outDir, "MAPS.PAK"));
			var rt = tilePak.Write(Path.Combine(outDir, "TILES.PAK"));
			report.Add($"MCD.PAK: {nSets} sets, {(rm.bytes + 512) / 1024} KB");
			report.Add($"MAPS.PAK: {nBlocks} blocks, {(rb.bytes + 512) / 1024} KB; RMP: {nodesTotal} nodes, max {nodesMax} in {nodesMaxBlock}, {nodesOut} outside block, {linksToOut} links to outside/missing nodes");
			report.Add($"TILES.PAK: {(rt.bytes + 512) / 1024} KB");
			return (nSets, nBlocks, mcdBytes, mapBytes, tileBytes);
		}
	}
}
