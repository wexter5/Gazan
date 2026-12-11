package dev.gazan.loader;

import dev.gazan.vm.Gvm;

import java.lang.reflect.Array;
import java.lang.reflect.Constructor;
import java.lang.reflect.Executable;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.function.Consumer;
import java.util.function.Function;

final class JavaInterop implements Gvm.JavaAccess {
    @FunctionalInterface
    interface Callback {
        Object invoke(String method, Object[] arguments);
    }

    private record StaticType(Class<?> type) {}
    private record Typed(Class<?> type, Object value) {}
    private record Match(Executable executable, Object[] arguments, Class<?>[] types, int phase) {}

    private static final Map<String, Class<?>> PRIMITIVES = Map.of(
        "boolean", boolean.class, "byte", byte.class, "short", short.class, "char", char.class,
        "int", int.class, "long", long.class, "float", float.class, "double", double.class);
    private static final Map<Class<?>, Class<?>> WRAPPERS = Map.of(
        boolean.class, Boolean.class, byte.class, Byte.class, short.class, Short.class, char.class, Character.class,
        int.class, Integer.class, long.class, Long.class, float.class, Float.class, double.class, Double.class);
    private static final List<Class<?>> NUMERIC = List.of(
        byte.class, short.class, int.class, long.class, float.class, double.class);

    private static final ClassValue<Map<String, List<Method>>> METHODS = new ClassValue<>() {
        @Override
        protected Map<String, List<Method>> computeValue(Class<?> type) {
            return Arrays.stream(type.getMethods())
                .filter(method -> !method.isBridge() && !method.isSynthetic())
                .collect(java.util.stream.Collectors.groupingBy(Method::getName));
        }
    };

    private final ClassLoader loader;
    private final Object[] context;
    private final Function<String, Callback> callbacks;
    private final Consumer<Object> onReturn;

    JavaInterop(ClassLoader loader, Object[] context, Function<String, Callback> callbacks, Consumer<Object> onReturn) {
        this.loader = loader;
        this.context = context;
        this.callbacks = callbacks;
        this.onReturn = onReturn;
    }

    @Override public Object context(int index) { return context[index]; }
    @Override public Object type(Object name) { return new StaticType(resolve(name)); }

    Class<?> resolve(Object name) {
        if (name instanceof StaticType ref) return ref.type();
        if (name instanceof Class<?> type) return type;
        if (!(value(name) instanceof String text)) throw failure("Требуется полное имя класса Java.");
        var primitive = PRIMITIVES.get(text);
        if (primitive != null) return primitive;
        if (text.endsWith("[]")) return resolve(text.substring(0, text.length() - 2)).arrayType();
        try {
            return Class.forName(text, false, loader);
        } catch (ClassNotFoundException | LinkageError error) {
            throw new IllegalArgumentException("Класс Java недоступен: " + text, error);
        }
    }

    @Override
    public Object construct(Object type, Object[] arguments) {
        var cls = resolve(type);
        var match = select(Arrays.asList(cls.getConstructors()), arguments, cls.getName());
        try {
            return ((Constructor<?>) match.executable()).newInstance(match.arguments());
        } catch (InvocationTargetException error) {
            throw invocationFailure(cls.getName(), error);
        } catch (ReflectiveOperationException error) {
            throw new IllegalArgumentException("Не удалось создать " + cls.getName(), error);
        }
    }

    @Override
    public Object call(Object target, String name, Object[] arguments) {
        Object receiver = target instanceof StaticType ? null : requireObject(target);
        Class<?> type = target instanceof StaticType ref ? ref.type() : receiver.getClass();
        var candidates = new ArrayList<Method>();
        for (Method method : METHODS.get(type).getOrDefault(name, List.of())) {
            if (Modifier.isStatic(method.getModifiers()) != (receiver == null)) continue;
            Method accessible = method.canAccess(receiver) ? method : publicDeclaration(type, method, receiver);
            if (accessible != null && !candidates.contains(accessible)) candidates.add(accessible);
        }
        String label = type.getName() + "." + name;
        var match = select(candidates, arguments, label);
        try {
            Object result = ((Method) match.executable()).invoke(receiver, match.arguments());
            onReturn.accept(result);
            return result;
        } catch (InvocationTargetException error) {
            throw invocationFailure(label, error);
        } catch (IllegalAccessException error) {
            throw new IllegalArgumentException("Метод Java недоступен: " + label, error);
        }
    }

    private static Method publicDeclaration(Class<?> type, Method method, Object receiver) {
        if (type == null) return null;
        for (var iface : type.getInterfaces()) {
            var candidate = publicDeclaration(iface, method, receiver);
            if (candidate != null) return candidate;
        }
        if (Modifier.isPublic(type.getModifiers())) {
            try {
                var candidate = type.getMethod(method.getName(), method.getParameterTypes());
                if (candidate.canAccess(receiver)) return candidate;
            } catch (NoSuchMethodException ignored) {
                // This member may be declared by a different branch of the hierarchy.
            }
        }
        return publicDeclaration(type.getSuperclass(), method, receiver);
    }

    @Override
    public Object field(Object target, String name) {
        Object receiver = target instanceof StaticType ? null : requireObject(target);
        Class<?> type = target instanceof StaticType ref ? ref.type() : receiver.getClass();
        if (receiver == null && name.equals("class")) return type;
        if (type.isArray() && receiver != null && name.equals("length")) return Array.getLength(receiver);
        try {
            var field = type.getField(name);
            if (Modifier.isStatic(field.getModifiers()) != (receiver == null)) throw new NoSuchFieldException(name);
            return field.get(receiver);
        } catch (ReflectiveOperationException error) {
            throw new IllegalArgumentException("Поле Java недоступно: " + type.getName() + "." + name, error);
        }
    }

    @Override
    public Object index(Object target, Object key) {
        var collection = requireObject(target);
        Object index = value(key);
        if (collection instanceof Map<?, ?> map) return map.get(index);
        if (index instanceof Integer i) {
            if (collection.getClass().isArray()) return Array.get(collection, i);
            if (collection instanceof List<?> list) return list.get(i);
        }
        throw failure("Индексация требует Map либо массива или List с целым индексом.");
    }

    @Override
    public Object proxy(Object type, Object name) {
        var iface = resolve(type);
        if (!iface.isInterface() || !Modifier.isPublic(iface.getModifiers()))
            throw failure("Требуется открытый интерфейс Java: " + iface.getName());
        if (!(value(name) instanceof String label)) throw failure("Требуется имя обработчика Gazan.");
        int separator = label.indexOf(':');
        String handler = separator < 0 ? label : label.substring(0, separator);
        String defaultOverride = separator < 0 ? "" : label.substring(separator + 1);
        if (separator >= 0 && Arrays.stream(iface.getMethods())
            .noneMatch(method -> method.isDefault() && method.getName().equals(defaultOverride)))
            throw failure("Метод интерфейса по умолчанию не найден: " + defaultOverride);
        var callback = callbacks.apply(handler);
        return Proxy.newProxyInstance(iface.getClassLoader(), new Class<?>[]{iface}, (self, method, args) -> {
            if (method.getDeclaringClass() == Object.class) {
                return switch (method.getName()) {
                    case "equals" -> self == args[0];
                    case "hashCode" -> System.identityHashCode(self);
                    default -> "Gazan " + iface.getName() + " (" + label + ")";
                };
            }
            if (method.isDefault() && !method.getName().equals(defaultOverride))
                return InvocationHandler.invokeDefault(self, method, args);
            Object result = callback.invoke(method.getName(), args == null ? new Object[0] : args);
            var returns = method.getReturnType();
            if (returns == void.class) return null;
            if (conversion(returns, result) < 0)
                throw failure("Обработчик «" + label + "» должен вернуть " + returns.getTypeName() + ".");
            return convert(returns, value(result));
        });
    }

    @Override
    public Object cast(Object type, Object value) {
        var cls = resolve(type);
        Object raw = value(value);
        if (cls.isPrimitive()) {
            Class<?> source = primitive(raw == null ? null : raw.getClass());
            if (source == null || (source == boolean.class) != (cls == boolean.class))
                throw failure("Невозможно привести значение к " + cls.getName() + ".");
            return new Typed(cls, convert(cls, raw));
        }
        return new Typed(cls, cls.cast(raw));
    }

    @Override
    public Object value(Object value) {
        return switch (value) {
            case Typed typed -> typed.value();
            case StaticType type -> type.type();
            case null, default -> value;
        };
    }

    private Object requireObject(Object target) {
        return Objects.requireNonNull(value(target), "Объект Java равен null («ничего»).");
    }

    private Match select(List<? extends Executable> candidates, Object[] arguments, String name) {
        List<Match> matches = new ArrayList<>();
        for (var candidate : candidates) {
            var match = match(candidate, arguments, false);
            if (match == null && candidate.isVarArgs()) match = match(candidate, arguments, true);
            if (match != null) matches.add(match);
        }
        int phase = matches.stream().mapToInt(Match::phase).min().orElse(-1);
        if (phase < 0) throw failure("Нет подходящей перегрузки Java: " + name + " (" + arguments.length + " арг.).");
        matches.removeIf(match -> match.phase() != phase);
        var best = matches.stream()
            .filter(match -> matches.stream().noneMatch(other -> other != match && moreSpecific(other, match)))
            .toList();
        if (best.size() != 1) throw failure("Неоднозначная перегрузка Java: " + name + ". Уточните тип через типЯва.");
        return best.getFirst();
    }

    private Match match(Executable executable, Object[] args, boolean spread) {
        Class<?>[] parameters = executable.getParameterTypes();
        int fixed = spread ? parameters.length - 1 : parameters.length;
        if ((!spread && args.length != fixed) || args.length < fixed) return null;
        Object[] converted = new Object[parameters.length];
        var types = Arrays.copyOf(parameters, Math.max(args.length, parameters.length));
        int phase = spread ? 2 : 0;
        Class<?> component = spread ? parameters[fixed].componentType() : null;
        Object tail = spread ? Array.newInstance(component, args.length - fixed) : null;
        if (spread) Arrays.fill(types, fixed, types.length, component);
        for (int i = 0; i < args.length; i++) {
            int conversion = conversion(types[i], args[i]);
            if (conversion < 0) return null;
            phase = Math.max(phase, conversion);
            Object value = convert(types[i], value(args[i]));
            if (i < fixed) converted[i] = value;
            else Array.set(tail, i - fixed, value);
        }
        if (spread) converted[fixed] = tail;
        return new Match(executable, converted, types, phase);
    }

    private static boolean moreSpecific(Match left, Match right) {
        if (left.types().length != right.types().length) return false;
        boolean stricter = false;
        for (int i = 0; i < left.types().length; i++) {
            Class<?> a = left.types()[i], b = right.types()[i];
            if (a == b) continue;
            if (a.isPrimitive() != b.isPrimitive() || !assignable(b, a)) return false;
            stricter = true;
        }
        if (stricter) return true;
        Class<?> a = left.executable().getDeclaringClass(), b = right.executable().getDeclaringClass();
        return a != b && b.isAssignableFrom(a);
    }

    private int conversion(Class<?> target, Object argument) {
        Object raw = value(argument);
        Class<?> source;
        if (argument instanceof Typed typed) {
            source = typed.type();
        } else {
            if (raw == null) return target.isPrimitive() ? -1 : 0;
            source = raw.getClass();
            var primitive = primitive(source);
            if (primitive != null) source = primitive;
        }
        if (raw == null && target.isPrimitive()) return -1;
        if (assignable(target, source)) return 0;
        if (source.isPrimitive() == target.isPrimitive()) return -1;
        if (source.isPrimitive()) return target.isAssignableFrom(WRAPPERS.get(source)) ? 1 : -1;
        var primitive = primitive(source);
        return primitive != null && assignable(target, primitive) ? 1 : -1;
    }

    private static boolean assignable(Class<?> target, Class<?> source) {
        if (target.isAssignableFrom(source)) return true;
        if (!target.isPrimitive() || !source.isPrimitive()) return false;
        if (source == char.class) return target == int.class || target == long.class || target == float.class || target == double.class;
        int from = NUMERIC.indexOf(source), to = NUMERIC.indexOf(target);
        return from >= 0 && to >= from;
    }

    private static Class<?> primitive(Class<?> wrapper) {
        for (var entry : WRAPPERS.entrySet()) {
            if (entry.getValue() == wrapper) return entry.getKey();
        }
        return null;
    }

    private static Object convert(Class<?> target, Object value) {
        if (!target.isPrimitive() || target == boolean.class) return value;
        if (target == char.class && value instanceof Character) return value;
        Number number = value instanceof Character ch ? Integer.valueOf(ch) : (Number) value;
        if (target == double.class) return number.doubleValue();
        if (target == float.class) return number.floatValue();
        if (target == long.class) return number.longValue();
        if (target == int.class) return number.intValue();
        if (target == short.class) return number.shortValue();
        if (target == byte.class) return number.byteValue();
        return (char) number.intValue();
    }

    private static IllegalArgumentException failure(String message) {
        return new IllegalArgumentException(message);
    }

    private static IllegalStateException invocationFailure(String member, InvocationTargetException error) {
        var cause = error.getCause();
        if (cause instanceof Error fatal) throw fatal;
        return new IllegalStateException(member + ": " + cause, cause);
    }
}
