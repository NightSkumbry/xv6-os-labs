#let title(
  variant: "ProcFS",
  doc
) = {
  [

// --- Титульный лист ---
#align(center)[
  #text(weight: "bold")[Университет ИТМО]\
  Мегафакультет компьютерных технологий и управления \
  Факультет программной инженерии и компьютерной техники
]

#v(4fr)

#align(center)[
  #text(size: 16pt, weight: "bold")[Дополнительное задание: Proc FS (/proc)]
  \
  #text(size: 14pt)[Операционные системы (Xv6 RISC-V)]\
  #text(size: 14pt)[Вариант: #variant]
]

#v(3fr)

#align(right)[
  #block(width: 50%)[
    #set align(left)
    *Выполнил:*  \
    Осипов В. В. \
    Группа P3319 \
    *Преподаватель:* \
    Бойко В. А.
  ]
]

#v(2fr)

#align(center)[Санкт-Петербург, 2026]


#doc
]
}
