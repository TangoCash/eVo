# help texts for the HELP key: help.json, built into the module
help_SRCS   := help.cpp
help_CFLAGS := -I$(B)/modules/help
help_LIBS   :=

# help.json as a C++ raw string literal (texts.inc), included by help.cpp
$(B)/modules/help/texts.inc: modules/help/help.json
	@mkdir -p $(@D)
	{ printf 'R"evohelp('; cat $<; printf ')evohelp"'; } > $@

$(B)/modules/help/help.o: $(B)/modules/help/texts.inc
