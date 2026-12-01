--!nonstrict
-- Control centre tile that opens the icons panel.

shortcut.setLabel(aurora.tr("title"))
shortcut.setIcon("icons")

function onClick()
  aurora.togglePanel("vn1k/icons:manager")
end
