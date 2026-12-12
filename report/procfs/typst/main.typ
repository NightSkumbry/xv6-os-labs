#import "title.typ": title
#import "task_description.typ": description
#import "task_work.typ": work
#import "files.typ": files
#import "result.typ": result

// Стили
#set text(font: "Liberation Serif", size: 12pt, lang: "ru")

#set par(justify: true, first-line-indent: 1.25cm, leading: 0.65em)
#show figure: set block(breakable: true)
#show table: set par(justify: false, first-line-indent: 0pt)
#show table.cell: set block(breakable: false)
#set heading(numbering: (..nums) => {
  let vals = nums.pos()
  if vals.len() <= 1 {
    return none
  } else {
    let sub_vals = vals.slice(1)
    return numbering("1.1.", ..sub_vals)
  }
})

#show image: it => block(fill: rgb("#dddddd"), inset: 5pt, radius: 8pt, text(it))
#show link: it => text(fill: rgb("#0b57d0"), underline(it))
#show raw: it => {
  if it.block {
    block(fill: rgb("#dddddd"), inset: 5pt, radius: 8pt, breakable: true, width: 100%, text(it))
  } else {
    box(fill: rgb("#ffffff"), inset: (x: 3pt, y: 0pt), outset: (y: 3pt), radius: 3pt, text(it))
  }
}

// Документ
#show: title.with(variant: "ProcFS")

#pagebreak()
#set page(
  paper: "a4",
  margin: (top: 2cm, bottom: 2cm, left: 2.5cm, right: 1.5cm),
  numbering: "1"
)
#counter(page).update(1)

#outline(title: "Содержание", indent: auto)
#pagebreak()

#show: description.with()

#show: work.with()

#show: files.with()

#show: result.with()
