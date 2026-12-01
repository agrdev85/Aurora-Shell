--!nonstrict
barWidget.setGlyph("pointer")
barWidget.setText(aurora.tr("title"))

function onClick()
	aurora.togglePanel("agrstudio/cursor-manager:manager")
end
