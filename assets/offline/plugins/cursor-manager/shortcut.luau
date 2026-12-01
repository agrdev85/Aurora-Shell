--!nonstrict
shortcut.setLabel(aurora.tr("title"))
shortcut.setIcon("pointer")

function onClick()
	aurora.togglePanel("agrstudio/cursor-manager:manager")
end
