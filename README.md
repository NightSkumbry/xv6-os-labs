# Операционные системы — Лабораторные работы (Xv6 RISC-V)

| Студент | Группа | ИСУ |
| :--- | :---: | :---: |
| Осипов В. В. | P3319 | 466972 |

## Лабораторные работы

| № | Лабораторная работа | Уровень | Отчёт | Комит | Дата сдачи | Оценка |
| :-: | :--- | :-: | :--- | :-: | :-: | :-: |
| 1 | [Shebang](doc/lab/shebang.md) | M\* | [PDF](report/shebang/main.pdf) · [Typst](report/shebang/typst) | [`e663386`](https://github.com/NightSkumbry/xv6-os-labs/commit/e6633863a031fae60a018f2950fe01e5d5fa13cf) | 17.11.2026 | A |
| 2 | [Hugepages](doc/lab/hugepage.md) | L | [PDF](report/hugepage/main.pdf) · [Typst](report/hugepage/typst) | [`b9ed3a4`](https://github.com/NightSkumbry/xv6-os-labs/commit/b9ed3a4824fdee6dafbc65890f21723bc47293ac) | 01.12.2026 | A |
| 3 | [Swap](doc/lab/swap.md) | XL\*\* | [PDF](report/swap/main.pdf) · [Typst](report/swap/typst) | [`ecff2c1`](https://github.com/NightSkumbry/xv6-os-labs/commit/ecff2c11ad99a406d0e930d56d0aa887ce3731f2) | 11.12.2026 | A |
| Доп | [Proc FS](doc/lab/procfs.md) | +1\*\* | [PDF](report/procfs/main.pdf) · [Typst](report/procfs/typst) | [`49b256d`](https://github.com/NightSkumbry/xv6-os-labs/commit/49b256df5a89250b42f53edd265ed3cb1e18e017) | 11.12.2026 | + |

\* *Уровень `M` актуален на момент сдачи (`17.11.2026`), позднее сложность задания была снижена до `S`.*  
\*\* *Уровень `XL` актуален после сдачи допа. Без допа уровень был `L`.*

## Сборка и запуск

```bash
make clean && make qemu
```

Доступные команды и тесты внутри QEMU:
- `runtests` — `#!/sh`-сценарий последовательного запуска `shebangtest` (11 тестов), `hugepagetest` (9 тестов), `swaptest` (9 тестов) и `proctest` (7 проверок);
- `/proc` — виртуальная ФС для инспекции (`/proc/meminfo`, `/proc/swapinfo`, `/proc/uptime`, `/proc/<pid>/status`, `/proc/<pid>/smaps`, алиас `/proc/self`) и управления ядром через запись (`echo <1..16> > /proc/shebang_depth`, `echo <0|1> > /proc/huge_enable`, `echo <0|1> > /proc/swap_enable`);
- `usertests` — полный регрессионный прогон Xv6.

## Добавленные системные вызовы

| Номер | Системный вызов | Лабораторная | Назначение |
| :-: | :--- | :--- | :--- |
| `24` | `pgpte(void *va, int level)` | 2 (Hugepages) | Возвращает `pte_t` таблицы Sv39 для `va` на уровне `0..2` |
| `25` | `swap_balloon(int keep_ram_pages, int reserve_swap_slots)` | 3 (Swapping) | Занимает свободную 4 КБ RAM сверх `keep_ram_pages` и резервирует `reserve_swap_slots` слотов подкачки для тестов |
| `26` | `swap_stats(int what)` | 3 (Swapping) | Возвращает число свободных кадров 4 КБ RAM (`0`) или свободных слотов подкачки (`1`) |

*Системный вызов `set_shebang_depth` (`23`) и утилита `shebangdepth` удалены в дополнительном задании `Proc FS` и заменены интерфейсом `/proc/shebang_depth`.*
