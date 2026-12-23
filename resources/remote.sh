[ -n "$1" ] && cd -- "$1" 2>/dev/null
AXETERM_TTY=$(tty); COLORTERM=truecolor; TERM_PROGRAM=axeTerm
export AXETERM_TTY COLORTERM TERM_PROGRAM
S=${SHELL:-/bin/sh}
T=$(mktemp -d "${TMPDIR:-/tmp}/axeterm.XXXXXX" 2>/dev/null) || exec "$S" -l
case ${S##*/} in
bash)
cat > "$T/rc" <<"END"
[ -r /etc/profile ] && . /etc/profile
for __axe_f in ~/.bash_profile ~/.bash_login ~/.profile; do [ -r "$__axe_f" ] && { . "$__axe_f"; break; }; done
unset __axe_f
__axe_before() { __axe_r=$?; [ "$__axe_ran" = 1 ] && printf "\033]133;D;%s\007" "$__axe_r"; __axe_ran=0; printf "\033]7;file://%s%s\007" "${HOSTNAME:-remote}" "$PWD"; return $__axe_r; }
__axe_after() { __axe_r=$?; case $PS1 in *"133;A"*) ;; *) PS1="\[\033]133;A\007\]$PS1\[\033]133;B\007\]" ;; esac; __axe_ready=1; return $__axe_r; }
PROMPT_COMMAND="__axe_before${PROMPT_COMMAND:+; $PROMPT_COMMAND}; __axe_after"
if [ "${BASH_VERSINFO[0]}" -gt 4 ] || [ "${BASH_VERSINFO[0]}.${BASH_VERSINFO[1]}" = 4.4 ]; then
__axe_some=1 # must not be empty, or older versions never get to the second half
PS0="\033]133;C\007\${__axe_some:\$((__axe_ran=1,0)):0}"
else # no PS0 yet: the first command after a prompt, unless that is the next prompt
__axe_debug() { [ "$__axe_ready" = 1 ] && [ -z "$COMP_LINE" ] || return 0; __axe_ready=0; case $BASH_COMMAND in __axe_before*) ;; *) __axe_ran=1; printf "\033]133;C\007" ;; esac; return 0; }
trap __axe_debug DEBUG
fi
END
printf "rm -rf \"%s\"\n" "$T" >> "$T/rc"
exec bash --rcfile "$T/rc" -i ;;
zsh)
cat > "$T/.zshenv" <<"END"
__axe_t=$ZDOTDIR
if [ -n "$AXETERM_ZDOTDIR" ]; then ZDOTDIR=$AXETERM_ZDOTDIR; else unset ZDOTDIR; fi
unset AXETERM_ZDOTDIR
[ -r "${ZDOTDIR:-$HOME}/.zshenv" ] && . "${ZDOTDIR:-$HOME}/.zshenv"
rm -rf "$__axe_t"; unset __axe_t
if [[ -o interactive ]]; then
__axe_precmd() { local r=$?; [[ $__axe_ran == 1 ]] && printf "\033]133;D;%s\007" $r; __axe_ran=0; printf "\033]7;file://%s%s\007" "${HOST:-remote}" "$PWD"
  [[ $PS1 == *"133;A"* ]] || PS1="%{"$(printf "\033]133;A\007")"%}$PS1%{"$(printf "\033]133;B\007")"%}"; return $r; }
__axe_preexec() { __axe_ran=1; printf "\033]133;C\007"; }
typeset -ga precmd_functions preexec_functions
precmd_functions+=(__axe_precmd); preexec_functions+=(__axe_preexec)
fi
END
AXETERM_ZDOTDIR=$ZDOTDIR; ZDOTDIR=$T; export AXETERM_ZDOTDIR ZDOTDIR
exec zsh -l -i ;;
fish)
rm -rf "$T"
exec fish -l -i -C "function __axe_a --on-event fish_prompt; printf \"\\033]7;file://%s%s\\007\\033]133;A\\007\" (hostname) \$PWD; end; function __axe_c --on-event fish_preexec; printf \"\\033]133;C\\007\"; end; function __axe_d --on-event fish_postexec; printf \"\\033]133;D;%s\\007\" \$status; end" ;;
*) rm -rf "$T"; exec "$S" -l ;;
esac
