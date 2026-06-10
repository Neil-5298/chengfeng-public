#!/usr/bin/env python3
"""Convert Qt qDebug/qWarning/qCritical/qInfo to spdlog in all client/src and server/src .cpp/.h files."""

import os
import re
import sys

PROJECT_ROOT = "/opt/chengfeng"

# Map Qt log level to spdlog function
QT_TO_SPDLOG = {
    "qDebug":    "spdlog::debug",
    "qWarning":  "spdlog::warn",
    "qCritical": "spdlog::error",
    "qInfo":     "spdlog::info",
}

def is_qstring_type(text):
    """Heuristic: check if text looks like a QString variable/expression."""
    # Common QString patterns: variable names, .arg() calls, method calls on QStrings
    text = text.strip()
    if not text:
        return False
    if text.startswith('"') or text.startswith('QStringLiteral') or text.startswith('QString('):
        return False
    if text.startswith('R"(') or text.startswith('R"'):
        return False
    if re.match(r'^[A-Z_][A-Z_]*\(', text):  # static calls like QCoreApplication::...
        return False
    if text.startswith('//') or text.startswith('/*'):
        return False
    # Most likely a QString if it's a variable or method call
    return True

def extract_log_tokens(stream_ops):
    """Parse << stream operators from a qDebug/qWarning/etc line into format tokens."""
    tokens = []
    for op in stream_ops:
        op = op.strip()
        if not op:
            continue
        # Skip Qt stream manipulators
        if op in ('endl', 'flush', 'endl;', 'flush;', 'endl)', 'flush)'):
            continue
        if op.endswith(';'):
            op = op[:-1].rstrip()
            if not op:
                continue
        tokens.append(op)
    return tokens

def classify_token(token):
    """Classify a token: 'string_literal', 'qstring', 'number', 'variable', 'expression'"""
    token = token.strip()
    if token.startswith('"') or token.startswith('QStringLiteral(') or token.startswith('R"'):
        return 'string_literal'
    if token.startswith('QString('):
        return 'qstring'
    if re.match(r'^[\d.]+$', token):
        return 'number'
    return 'variable'

def token_to_fmt(token):
    """Convert a token to its format string representation."""
    token = token.strip()
    if token.startswith('"'):
        # String literal - extract the content
        inner = token[1:]
        if inner.endswith('"'):
            inner = inner[:-1]
        return inner
    if token.startswith('QStringLiteral('):
        inner = token[len('QStringLiteral('):]
        if inner.endswith(')'):
            inner = inner[:-1]
        # It's a string literal wrapped in QStringLiteral
        inner = inner.strip().strip('"')
        if inner.startswith('"'):
            inner = inner[1:]
        if inner.endswith('"'):
            inner = inner[:-1]
        return inner
    if token.startswith('R"('):
        # Raw string - just pass through
        return token
    return None  # Not a string literal, needs {} placeholder

def convert_log_line(line):
    """Convert a single qDebug/qWarning/qCritical/qInfo line to spdlog format.
    Returns (new_line, None) or (None, None) if not a log line.
    """
    line_stripped = line.strip()
    
    # Skip if not a Qt log line
    is_log = False
    log_func = None
    for qt_func, spdlog_func in QT_TO_SPDLOG.items():
        if qt_func + '()' in line_stripped:
            is_log = True
            log_func = qt_func
            break
    
    if not is_log:
        return None, None
    
    # Find the opening position of the log call
    idx = line.find(log_func + '()')
    prefix = line[:idx]
    
    # Find the complete log call - need to handle multi-line
    # For single line, find from idx to the semicolon
    after_call = line[idx + len(log_func) + 2:]  # after qDebug()
    
    # Parse the << stream operators
    # Pattern: << X << Y << Z;
    # We need to extract each token
    
    # Split by << but be careful about << inside strings
    # Simple approach: split on << and trim
    parts = []
    current = ""
    in_string = False
    string_char = None
    i = 0
    while i < len(after_call):
        c = after_call[i]
        if in_string:
            current += c
            if c == '\\':
                if i + 1 < len(after_call):
                    current += after_call[i + 1]
                    i += 2
                    continue
            elif c == string_char:
                in_string = False
            i += 1
        elif c == '"':
            current += c
            in_string = True
            string_char = '"'
            i += 1
        elif c == "'" and i + 1 < len(after_call) and after_call[i + 1] == "'":
            # Might be start of R"(...) - simplified
            current += c
            i += 1
        elif c == '<' and i + 1 < len(after_call) and after_call[i + 1] == '<':
            if current.strip():
                parts.append(current.rstrip())
            current = ""
            i += 2
        else:
            current += c
            i += 1
    
    if current.strip():
        # Remove trailing semicolon and whitespace
        remaining = current.rstrip()
        if remaining.endswith(';'):
            remaining = remaining[:-1].rstrip()
        if remaining:
            parts.append(remaining)
    
    # Now build spdlog format string
    fmt_parts = []
    fmt_args = []
    
    for part in parts:
        part = part.strip()
        if not part or part == 'endl' or part == 'flush':
            continue
        if part in ('endl;', 'flush;'):
            continue
        
        cls = classify_token(part)
        if cls == 'string_literal':
            # Extract string content
            t = token_to_fmt(part)
            if t is not None:
                fmt_parts.append(t)
            continue
        elif cls == 'variable':
            # Add {} placeholder and capture the argument
            fmt_parts.append("{}")
            # Check if this is a QString variable
            if is_qstring_type(part):
                fmt_args.append(f"{part}.toStdString()")
            else:
                fmt_args.append(part)
        elif cls == 'number':
            fmt_parts.append("{}")
            fmt_args.append(part)
        elif cls == 'qstring':
            fmt_parts.append("{}")
            # QString(...) expression
            inner = part[len('QString('):]
            if inner.endswith(')'):
                inner = inner[:-1]
            fmt_args.append(inner)
        else:
            fmt_parts.append("{}")
            fmt_args.append(part)
    
    # Build the format string
    fmt_str = "".join(fmt_parts)
    
    # Build the new log call
    spdlog_func = QT_TO_SPDLOG[log_func]
    
    if fmt_args:
        args_str = ", ".join(fmt_args)
        new_call = f'{spdlog_func}("{fmt_str}", {args_str})'
    else:
        new_call = f'{spdlog_func}("{fmt_str}")'
    
    # Handle multi-line lines - preserve indentation
    new_line = prefix + new_call
    
    return new_line, log_func

def convert_qt_log_line_manual(content, start_pos):
    """More robust manual parser for Qt log lines."""
    # Find the log function
    for qt_func in QT_TO_SPDLOG:
        pos = content.find(qt_func + '()', start_pos)
        if pos >= 0:
            return pos, None  # Signal we need to handle this
    
    return -1, None


def process_file(filepath):
    """Process a single file: replace Qt logging with spdlog."""
    with open(filepath, 'r') as f:
        content = f.read()
    
    original = content
    modified = False
    
    # Check if file has any Qt logging calls
    has_qt_logging = False
    for qt_func in QT_TO_SPDLOG:
        if qt_func + '()' in content:
            has_qt_logging = True
            break
    
    has_qdebug_include = '#include <QDebug>' in content
    
    if not has_qt_logging and not has_qdebug_include:
        return False
    
    lines = content.split('\n')
    new_lines = []
    i = 0
    has_spdlog_include_added = False
    
    while i < len(lines):
        line = lines[i]
        
        # Replace #include <QDebug> with #include "spdlog/spdlog.h" (only if file has logging)
        if '#include <QDebug>' in line and '//' not in line.split('#include <QDebug>')[0]:
            if has_qt_logging:
                new_lines.append('#include "spdlog/spdlog.h"')
                has_spdlog_include_added = True
                modified = True
            else:
                # File has QDebug include but no Qt logging - just remove the line (skip it)
                modified = True
            i += 1
            continue
        
        # Check if this is a Qt log line
        is_qt_log = False
        for qt_func in QT_TO_SPDLOG:
            if qt_func + '()' in line:
                is_qt_log = True
                break
        
        if is_qt_log:
            # Check if line continues (ends without semicolon or the log call is incomplete)
            combined = line
            look_ahead = i + 1
            while ';' not in combined.strip().split('//')[0].rstrip()[-5:] and look_ahead < min(i + 30, len(lines)):
                combined += '\n' + lines[look_ahead]
                look_ahead += 1
            
            # Try to convert using the simple parser
            new_line, log_func = convert_log_line(line)
            
            if new_line is None:
                # Manual conversion fallback
                new_lines.append(line)
                i += 1
                continue
            
            # Add spdlog include if not already added
            if not has_spdlog_include_added and '#include "spdlog/spdlog.h"' not in content:
                # Find where to insert the spdlog include
                # Insert after the last #include line before first code
                # But we're processing line by line, so check if already added
                pass
            
            new_lines.append(new_line)
            modified = True
            
            # Skip any continuation lines
            if look_ahead > i + 1:
                i = look_ahead
            else:
                i += 1
            continue
        
        new_lines.append(line)
        i += 1
    
    if not modified:
        return False
    
    # If file has Qt logging but spdlog include wasn't added (already had it or added via QDebug replacement)
    if has_qt_logging and not has_spdlog_include_added:
        # Check if spdlog include already exists
        if '#include "spdlog/spdlog.h"' not in content:
            # Insert after the last #include
            spdlog_include = '#include "spdlog/spdlog.h"'
            inserted = False
            for idx, line in enumerate(new_lines):
                if line.startswith('#include') or line.startswith('#include '):
                    continue
                else:
                    # Find the last #include line before this point
                    insert_idx = idx
                    for j in range(idx - 1, -1, -1):
                        if new_lines[j].strip().startswith('#') or new_lines[j].strip() == '':
                            insert_idx = j + 1
                            break
                        elif not new_lines[j].strip().startswith('#include'):
                            insert_idx = j + 1
                            break
                    new_lines.insert(insert_idx, spdlog_include)
                    inserted = True
                    break
            if not inserted:
                # Insert at beginning
                new_lines.insert(0, spdlog_include)
    
    result = '\n'.join(new_lines)
    
    with open(filepath, 'w') as f:
        f.write(result)
    
    return True

def main():
    src_dirs = [
        os.path.join(PROJECT_ROOT, "client/src"),
        os.path.join(PROJECT_ROOT, "server/src"),
    ]
    
    for src_dir in src_dirs:
        for root, dirs, files in os.walk(src_dir):
            # Skip moc files and build directories
            dirs[:] = [d for d in dirs if d != 'build']
            for fname in files:
                if fname.endswith('.cpp') or fname.endswith('.h'):
                    if 'moc_' in fname:
                        continue
                    filepath = os.path.join(root, fname)
                    if process_file(filepath):
                        print(f"  Modified: {os.path.relpath(filepath, PROJECT_ROOT)}")

if __name__ == '__main__':
    main()
