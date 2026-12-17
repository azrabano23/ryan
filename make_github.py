#!/usr/bin/env python3
"""Snapshots a GitHub user's contribution graph for the board and the preview.

    python3 make_github.py RyanRana

Needs the GitHub CLI (gh), signed in. Writes ipom_keychain/github_data.h and art/github_data.js.
"""
import datetime, json, subprocess, sys

WEEKS = 26   # columns shown, newest on the right

user = sys.argv[1] if len(sys.argv) > 1 else 'RyanRana'
q = 'query($u:String!){user(login:$u){contributionsCollection{contributionCalendar{totalContributions ' \
    'weeks{contributionDays{date contributionCount contributionLevel}}}}}}'
out = subprocess.run(['gh', 'api', 'graphql', '-f', 'query=' + q, '-f', 'u=' + user],
                     check=True, capture_output=True, text=True).stdout
cal = json.loads(out)['data']['user']['contributionsCollection']['contributionCalendar']
LEVEL = {'NONE': 0, 'FIRST_QUARTILE': 1, 'SECOND_QUARTILE': 2, 'THIRD_QUARTILE': 3, 'FOURTH_QUARTILE': 4}

days = [d for w in cal['weeks'] for d in w['contributionDays']]
i = len(days) - 1
if days[i]['contributionCount'] == 0:   # today doesn't break the streak yet
    i -= 1
streak = 0
while i >= 0 and days[i]['contributionCount'] > 0:
    streak, i = streak + 1, i - 1
longest = run = 0
for d in days:
    run = run + 1 if d['contributionCount'] else 0
    longest = max(longest, run)

grid = []   # [week][weekday], 9 = not happened yet
for w in cal['weeks'][-WEEKS:]:
    col = [9] * 7
    for d in w['contributionDays']:
        col[datetime.date.fromisoformat(d['date']).isoweekday() % 7] = LEVEL[d['contributionLevel']]
    grid.append(col)
asof = datetime.date.fromisoformat(days[-1]['date']).strftime('%b %d').upper()
total = cal['totalContributions']

with open('ipom_keychain/github_data.h', 'w') as f:
    f.write(f'// Made by make_github.py from github.com/{user} - do not edit by hand.\n#pragma once\n#include <Arduino.h>\n\n')
    f.write(f'const char *GH_USER = "{user}", *GH_ASOF = "{asof}";\n')
    f.write(f'const int GH_STREAK = {streak}, GH_LONGEST = {longest}, GH_TOTAL = {total}, GH_WEEKS = {WEEKS};\n')
    f.write('const uint8_t GH_GRID[GH_WEEKS][7] = {\n' + ',\n'.join('  {' + ','.join(map(str, c)) + '}' for c in grid) + '\n};\n')
with open('art/github_data.js', 'w') as f:
    f.write('// Made by make_github.py - do not edit by hand.\n')
    f.write('const GH = ' + json.dumps({'user': user, 'asof': asof, 'streak': streak, 'longest': longest,
                                        'total': total, 'grid': grid}) + ';\n')
print(f'{user}: streak {streak}, longest {longest}, {total} contributions, as of {asof}')
